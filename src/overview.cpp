#include "overview.hpp"
#include "glow.hpp"
#include "overview_layout.hpp"
#include "settings.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/devices/IKeyboard.hpp>
#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/BorderPassElement.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>
#include <hyprland/src/render/scene/SceneSelection.hpp>
#include <hyprland/protocols/wlr-layer-shell-unstable-v1.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>

#include <linux/input-event-codes.h>

#include <algorithm>
#include <string>
#include <vector>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    namespace {

        // How it looks.
        constexpr float  DIM          = 0.45F; // wallpaper behind the matrix
        constexpr float  TILE_FILL    = 0.08F; // a workspace's frame, frosted
        constexpr float  EMPTY_FILL   = 0.03F; // a cell with no workspace
        constexpr double ROUNDING     = 12.0;  // logical px
        constexpr auto   REFRESH      = std::chrono::milliseconds(50); // live tiles, 20 times a second

        struct SBorderStyle {
            CHyprColor colour;
            int        width;
        };

        // Hyprland draws the workspace's windows through renderer functions
        // it keeps protected. A using-declaration in a subclass names them;
        // the pointers still belong to IHyprRenderer and are called on it.
        struct SRendererAccess : Render::IHyprRenderer {
            using IHyprRenderer::renderAllClientsForWorkspace;
            using IHyprRenderer::renderBackground;
            using IHyprRenderer::renderLayer;
        };

        using RenderClientsFn = void (Render::IHyprRenderer::*)(Render::CRenderContext&, PHLMONITOR, PHLWORKSPACE, const Time::steady_tp&, Render::eSceneMode, const Vector2D&,
                                                                const float&);
        using RenderBackgroundFn = void (Render::IHyprRenderer::*)(Render::CRenderContext&, PHLMONITOR);
        using RenderLayerFn      = void (Render::IHyprRenderer::*)(Render::CRenderContext&, PHLLS, PHLMONITOR, const Time::steady_tp&, bool, bool, bool);

        constexpr RenderClientsFn RENDER_CLIENTS = &SRendererAccess::renderAllClientsForWorkspace;
        constexpr RenderBackgroundFn RENDER_BACKGROUND = &SRendererAccess::renderBackground;
        constexpr RenderLayerFn      RENDER_LAYER      = &SRendererAccess::renderLayer;

        struct STile {
            OverviewTile    tile;
            PHLWORKSPACEREF workspace;
            PHLMONITORREF   owner;
        };

        struct SState {
            bool                           open = false;
            PHLMONITORREF                  monitor; // where the matrix is drawn
            std::vector<STile>             tiles;   // in the monitor's logical coordinates
            std::optional<WorkspaceNumber> current, selected;
            Vector2D                       laidOutFor; // the monitor size the tiles were laid out for
            bool                           drawingTile = false;

            SP<CEventLoopTimer> refresh;
            CHyprSignalListener render, key, button, move, monitorRemoved;
        };

        SState& state() {
            static SState s;
            return s;
        }

        void damageAll() {
            for (const auto& m : State::monitorState()->monitors())
                g_pHyprRenderer->damageMonitor(m);
        }

        std::vector<OverviewTile> plainTiles() {
            std::vector<OverviewTile> out;
            for (const auto& t : state().tiles)
                out.push_back(t.tile);
            return out;
        }

        void close(std::optional<WorkspaceNumber> go) {
            auto& s = state();
            if (!s.open)
                return;
            s.open = false;
            if (s.refresh)
                s.refresh->updateTimeout(std::nullopt);
            damageAll();

            if (go && go != s.current) {
                const auto IT = std::ranges::find_if(s.tiles, [&](const auto& t) { return t.tile.exists && t.tile.id == *go; });
                if (IT != s.tiles.end() && IT->workspace.lock())
                    (void)Config::Actions::changeWorkspace(std::to_string(*go));
            }
            s.tiles.clear();
            s.monitor.reset();
        }

        // Lays the tiles out for a monitor from the workspaces there are now.
        void layout(const PHLMONITOR& MONITOR) {
            auto&         s      = state();
            const auto&   SCHEME = settings().scheme;
            OverviewInput input;
            input.screen = {0, 0, MONITOR->m_size.x, MONITOR->m_size.y};
            input.main   = {MONITOR->m_size.x, MONITOR->m_size.y};

            struct SFound {
                PHLWORKSPACE workspace;
                PHLMONITOR   owner;
                Cell         cell;
            };
            std::vector<SFound> found;
            bool                mainSet = false;
            for (const auto& ref : State::Workspace::state()->workspaces()) {
                const auto WS = ref.lock();
                if (!WS || WS->type() == Workspace::eWorkspaceType::SPECIAL)
                    continue;
                const auto ID    = WS->numberedID();
                const auto CELL  = ID ? cellOf(*ID, SCHEME) : std::nullopt;
                const auto OWNER = WS->m_monitor.lock();
                if (!CELL || !OWNER)
                    continue;
                found.push_back({WS, OWNER, *CELL});
                input.workspaces.push_back({.id = *ID, .row = CELL->row, .col = CELL->col});
                if (CELL->row == 0)
                    input.external = Size{OWNER->m_size.x, OWNER->m_size.y};
                else if (!mainSet) {
                    input.main = {OWNER->m_size.x, OWNER->m_size.y};
                    mainSet    = true;
                }
            }

            s.tiles.clear();
            for (const auto& tile : layoutOverview(input)) {
                STile t{.tile = tile, .workspace = {}, .owner = {}};
                for (const auto& f : found) {
                    if (tile.exists && f.workspace->numberedID() == tile.id) {
                        t.workspace = f.workspace;
                        t.owner     = f.owner;
                    }
                }
                s.tiles.push_back(t);
            }
            s.laidOutFor = MONITOR->m_size;
        }

        void open() {
            auto& s = state();
            if (s.open || g_pSessionLockManager->isSessionLocked())
                return;

            const auto MONITOR = Desktop::focusState()->monitor();
            if (!MONITOR || !MONITOR->m_enabled)
                return;

            layout(MONITOR);
            if (s.tiles.empty())
                return;

            s.monitor  = MONITOR;
            s.current  = MONITOR->m_activeWorkspace ? MONITOR->m_activeWorkspace->numberedID() : std::nullopt;
            s.selected = s.current;
            s.open     = true;
            if (s.refresh)
                s.refresh->updateTimeout(REFRESH);
            damageAll();
        }

        CBox pixels(const Rect& r, double scale) {
            return {r.x * scale, r.y * scale, r.w * scale, r.h * scale};
        }

        SBorderStyle borderOf(const STile& t) {
            const auto& s = state();
            if (!t.tile.exists)
                return {CHyprColor{1, 1, 1, 0.12}, 1};
            if (t.tile.id == s.selected)
                return {accentColour(), 3};
            if (t.tile.id == s.current)
                return {CHyprColor{1, 1, 1, 0.75}, 2};
            return {CHyprColor{1, 1, 1, 0.28}, 1};
        }

        void draw(Render::CRenderContext& ctx, const PHLMONITOR& monitor) {
            auto&      s        = state();
            auto*      renderer = g_pHyprRenderer.get();
            const auto NOW      = Time::steadyNow();

            // The background again (Hyprland's own, then the wallpaper
            // layers), over this monitor's windows.
            (renderer->*RENDER_BACKGROUND)(ctx, monitor);
            for (const auto& ref : monitor->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND]) {
                if (const auto LAYER = ref.lock())
                    (renderer->*RENDER_LAYER)(ctx, LAYER, monitor, NOW, false, false, false);
            }
            if (monitor != s.monitor.lock())
                return;

            // The monitor changed size (a mode change, a nested window resized).
            if (monitor->m_size != s.laidOutFor)
                layout(monitor);

            // Hyprland skips what it thinks windows cover, judging by their
            // full-size boxes; scaled into tiles they cover almost nothing.
            // Without this the wallpaper and frames under them would vanish.
            ctx.m_data.noSimplify = true;

            const double SCALE = monitor->m_scale;

            CRectPassElement::SRectData dim;
            dim.box   = {0, 0, monitor->m_transformedSize.x, monitor->m_transformedSize.y};
            dim.color = CHyprColor{0, 0, 0, DIM};
            ctx.m_pass.add(makeUnique<CRectPassElement>(dim));

            const int ROUND = int(std::round(ROUNDING * SCALE));
            for (const auto& t : s.tiles) {
                const auto BOX = pixels(t.tile.box, SCALE);

                CRectPassElement::SRectData fill;
                fill.box   = BOX;
                fill.color = CHyprColor{1, 1, 1, t.tile.exists ? TILE_FILL : EMPTY_FILL};
                fill.round = ROUND;
                fill.blur  = t.tile.exists;
                ctx.m_pass.add(makeUnique<CRectPassElement>(fill));

                const auto WORKSPACE = t.workspace.lock();
                const auto OWNER     = t.owner.lock();
                if (t.tile.exists && WORKSPACE && OWNER && OWNER->m_transformedSize.x > 0) {
                    // The workspace's own windows only, scaled into the tile,
                    // drawn as on their own monitor: Hyprland clips a surface
                    // by where it would be before scaling, so that has to be
                    // on screen. (Limit: a monitor larger in pixels than this
                    // one gets its tiles cropped.) Hyprland moves first and
                    // scales after, so the move is in unscaled pixels.
                    const float SCALE_TO_TILE = float(BOX.w / OWNER->m_transformedSize.x);
                    s.drawingTile             = true;
                    (renderer->*RENDER_CLIENTS)(ctx, OWNER, WORKSPACE, NOW, Render::eSceneMode::WORKSPACE_WINDOWS, Vector2D{BOX.x, BOX.y} / SCALE_TO_TILE,
                                                SCALE_TO_TILE);
                    s.drawingTile = false;
                }

                const auto                     STYLE = borderOf(t);
                CBorderPassElement::SBorderData border;
                border.box        = BOX;
                border.grad1      = Config::CGradientValueData{STYLE.colour};
                border.round      = ROUND;
                border.borderSize = int(std::round(STYLE.width * SCALE));
                ctx.m_pass.add(makeUnique<CBorderPassElement>(border));
            }
        }

        bool isModifier(uint32_t key) {
            switch (key) {
                case KEY_LEFTCTRL:
                case KEY_RIGHTCTRL:
                case KEY_LEFTSHIFT:
                case KEY_RIGHTSHIFT:
                case KEY_LEFTALT:
                case KEY_RIGHTALT:
                case KEY_LEFTMETA:
                case KEY_RIGHTMETA:
                case KEY_CAPSLOCK: return true;
                default: return false;
            }
        }

        void step(Direction direction) {
            auto& s = state();
            if (!s.selected)
                return;
            if (const auto NEXT = neighbourTile(plainTiles(), *s.selected, direction)) {
                s.selected = NEXT;
                damageAll();
            }
        }

        // Handles a key while open. Returns whether it is swallowed: every
        // key but modifiers is, so nothing types into a window you cannot see.
        bool onKey(uint32_t key, bool pressed) {
            if (isModifier(key))
                return false;
            if (!pressed)
                return true;
            switch (key) {
                case KEY_LEFT: step(Direction::Left); break;
                case KEY_RIGHT: step(Direction::Right); break;
                case KEY_UP: step(Direction::Up); break;
                case KEY_DOWN: step(Direction::Down); break;
                case KEY_ENTER:
                case KEY_KPENTER:
                case KEY_SPACE: close(state().selected); break;
                case KEY_ESC:
                case KEY_TAB: close(std::nullopt); break; // Tab: the shortcut again
                default: break;
            }
            return true;
        }

        std::optional<WorkspaceNumber> tileUnder(const Vector2D& global) {
            const auto MONITOR = state().monitor.lock();
            if (!MONITOR)
                return std::nullopt;
            const auto LOCAL = global - MONITOR->m_position;
            return tileAt(plainTiles(), {LOCAL.x, LOCAL.y});
        }

    }

    void overview::init() {
        auto& s = state();

        s.refresh = makeShared<CEventLoopTimer>(
            std::nullopt,
            [](SP<CEventLoopTimer> self, void*) {
                if (!state().open)
                    return;
                // Windows keep drawing; their tiles follow at this rate.
                if (const auto MONITOR = state().monitor.lock())
                    g_pHyprRenderer->damageMonitor(MONITOR);
                self->updateTimeout(REFRESH);
            },
            nullptr);
        g_pEventLoopManager->addTimer(s.refresh);

        s.render = Event::bus()->m_events.render.stage.listen([](const Event::SRenderStageEvent& e) {
            auto& s = state();
            if (!s.open || s.drawingTile || e.stage != RENDER_POST_WINDOWS || !e.context || !e.monitor)
                return;
            draw(e.context->get(), e.monitor);
        });

        s.key = Event::bus()->m_events.input.keyboard.key.listen([](const IKeyboard::SKeyEvent& e, Event::SCallbackInfo& info) {
            if (!state().open)
                return;
            if (onKey(e.keycode, e.state == WL_KEYBOARD_KEY_STATE_PRESSED))
                info.cancelled = true;
        });

        s.button = Event::bus()->m_events.input.mouse.button.listen([](const IPointer::SButtonEvent& e, Event::SCallbackInfo& info) {
            if (!state().open)
                return;
            info.cancelled = true;
            if (e.state == WL_POINTER_BUTTON_STATE_PRESSED && e.button == BTN_LEFT)
                clickAt(g_pInputManager->getMouseCoordsInternal());
        });

        s.move = Event::bus()->m_events.input.mouse.move.listen([](const Vector2D& pos, Event::SCallbackInfo&) {
            auto& s = state();
            if (!s.open)
                return;
            if (const auto HOVER = tileUnder(pos); HOVER && HOVER != s.selected) {
                s.selected = HOVER;
                damageAll();
            }
        });

        s.monitorRemoved = Event::bus()->m_events.monitor.removed.listen([](PHLMONITOR) {
            if (!state().monitor.lock() || !state().monitor->m_enabled)
                close(std::nullopt);
        });
    }

    void overview::shutdown() {
        auto& s = state();
        close(std::nullopt);
        s.render.reset();
        s.key.reset();
        s.button.reset();
        s.move.reset();
        s.monitorRemoved.reset();
        if (s.refresh) {
            g_pEventLoopManager->removeTimer(s.refresh);
            s.refresh.reset();
        }
    }

    void overview::toggle() {
        if (state().open)
            close(std::nullopt);
        else
            open();
    }

    bool overview::isOpen() {
        return state().open;
    }

    bool overview::drawingTile() {
        return state().drawingTile;
    }

    void overview::press(uint32_t keycode) {
        if (!state().open)
            return;
        onKey(keycode, true);
        onKey(keycode, false);
    }

    std::string overview::describe() {
        std::string out;
        for (const auto& t : state().tiles) {
            const auto& b = t.tile.box;
            out += std::to_string(t.tile.row) + "," + std::to_string(t.tile.col) + " " + (t.tile.exists ? std::to_string(t.tile.id) : std::string{"-"}) + " " +
                std::to_string(int(b.x)) + " " + std::to_string(int(b.y)) + " " + std::to_string(int(b.w)) + " " + std::to_string(int(b.h)) + "\n";
        }
        return out;
    }

    void overview::clickAt(const Vector2D& global) {
        if (!state().open)
            return;
        close(tileUnder(global)); // a click off the tiles just closes
    }

}
