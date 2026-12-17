#include "overview.hpp"
#include "glow.hpp"
#include "icons.hpp"
#include "overview_layout.hpp"
#include "settings.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/animation/AnimationManager.hpp>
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
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>

#include <hyprgraphics/image/Image.hpp>

#include <linux/input-event-codes.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    namespace {

        // How it looks.
        constexpr float  DIM          = 0.45F; // wallpaper behind the matrix
        constexpr float  TILE_FILL    = 0.08F; // a workspace's frame, frosted
        constexpr double ROUNDING     = 12.0;  // logical px, tiles and windows alike
        constexpr auto   REFRESH      = std::chrono::milliseconds(200); // titles and moved windows
        // The zoom in and out: Hyprland's speed is tenths of a second.
        constexpr const char* ZOOM_CURVE = "hyprplaneOverview";
        constexpr float       ZOOM_SPEED = 3.4F;
        // A window inside a tile: a dark card with its app's icon and title.
        const CHyprColor CARD_FILL{0.11, 0.11, 0.13, 0.94};
        const CHyprColor CARD_BORDER{1, 1, 1, 0.16};
        const CHyprColor TITLE_COLOUR{1, 1, 1, 0.88};
        constexpr double ICON_SHARE = 0.42; // of the card's shorter side
        constexpr double ICON_MIN = 12, ICON_MAX = 56;
        constexpr double TITLE_PX = 11, TITLE_GAP = 5, CARD_PADDING = 6;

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

        constexpr RenderClientsFn    RENDER_CLIENTS    = &SRendererAccess::renderAllClientsForWorkspace;
        constexpr RenderBackgroundFn RENDER_BACKGROUND = &SRendererAccess::renderBackground;
        constexpr RenderLayerFn      RENDER_LAYER      = &SRendererAccess::renderLayer;

        struct STile {
            OverviewTile    tile;
            PHLWORKSPACEREF workspace;
            PHLMONITORREF   owner;
        };

        struct SState {
            // Open from the first frame of zooming out to the last of zooming
            // back in; input is taken only once fully out.
            bool                           open = false, closing = false;
            PHLMONITORREF                  monitor; // where the matrix is drawn
            // 0: the workspace fills the screen; 1: the matrix as laid out.
            PHLANIMVAR<float>              zoom;
            SP<Hyprutils::Animation::SAnimationPropertyConfig> zoomCurve;
            // The tile the zoom goes to or from: where you are, or are going.
            std::optional<WorkspaceNumber> focus;
            std::vector<STile>             tiles;   // in the monitor's logical coordinates
            std::optional<WorkspaceNumber> current, selected;
            Vector2D                       laidOutFor; // the monitor size the tiles were laid out for
            // Textures by what they show; dropped on close.
            std::unordered_map<std::string, SP<Render::ITexture>> icons, titles;
            std::optional<icons::SSearch>                         iconSearch;
            bool                                                  drawing = false, drawingTile = false;

            SP<CEventLoopTimer> refresh;
            CHyprSignalListener render, key, button, move, monitorRemoved, reloaded;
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

        const STile* tileOf(std::optional<WorkspaceNumber> id) {
            if (!id)
                return nullptr;
            const auto& tiles = state().tiles;
            const auto  IT    = std::ranges::find_if(tiles, [&](const auto& t) { return t.tile.exists && t.tile.id == *id; });
            return IT == tiles.end() ? nullptr : &*IT;
        }

        bool fullyOpen() {
            const auto& s = state();
            return s.open && !s.closing && s.zoom && s.zoom->value() >= 1.F;
        }

        // The end of zooming back in: nothing of the overview is left.
        void finish() {
            auto& s = state();
            s.open    = false;
            s.closing = false;
            if (s.refresh)
                s.refresh->updateTimeout(std::nullopt);
            damageAll();
            s.tiles.clear();
            s.monitor.reset();
            s.focus.reset();
            s.icons.clear();
            s.titles.clear();
        }

        // Switches to a workspace on the overview's monitor at once: the
        // overview covers the screen, and it zooms into it as Hyprland's
        // own slide would.
        void switchNow(const PHLMONITOR& monitor, const PHLWORKSPACE& workspace) {
            const auto PREVIOUS = monitor->m_activeWorkspace;
            monitor->changeWorkspace(workspace);
            for (const auto& ws : {PREVIOUS, workspace}) {
                if (!ws)
                    continue;
                ws->m_renderOffset->warp();
                ws->m_alpha->warp();
            }
        }

        void close(std::optional<WorkspaceNumber> go) {
            auto& s = state();
            if (!s.open || s.closing)
                return;
            s.closing = true;

            const auto MONITOR = s.monitor.lock();
            const auto TARGET  = go && go != s.current ? tileOf(go) : nullptr;
            const auto WS      = TARGET ? TARGET->workspace.lock() : nullptr;
            s.focus            = s.current;
            if (WS && MONITOR) {
                if (WS->m_monitor == MONITOR) {
                    // Zoom into where you are going.
                    switchNow(MONITOR, WS);
                    if (MONITOR->m_activeWorkspace == WS)
                        s.focus = go;
                } else
                    // Another monitor's: back into this one's, and focus goes there.
                    (void)Config::Actions::changeWorkspace(std::to_string(*go));
            }
            if (!tileOf(s.focus) || !s.zoom || !MONITOR) {
                finish();
                return;
            }
            *s.zoom = 0.F;
            damageAll();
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
            s.focus    = s.current;
            s.open     = true;
            s.closing  = false;
            // Out of the workspace you are on; with no tile of its own (not
            // on the plane) the matrix just appears.
            if (s.zoom) {
                s.zoom->setValueAndWarp(tileOf(s.focus) ? 0.F : 1.F);
                *s.zoom = 1.F;
            }
            if (s.refresh)
                s.refresh->updateTimeout(REFRESH);
            damageAll();
        }

        CBox pixels(const Rect& r, double scale) {
            return {r.x * scale, r.y * scale, r.w * scale, r.h * scale};
        }

        SBorderStyle borderOf(const STile& t) {
            const auto& s = state();
            if (t.tile.id == s.selected)
                return {accentColour(), 3};
            if (t.tile.id == s.current)
                return {CHyprColor{1, 1, 1, 0.75}, 2};
            return {CHyprColor{1, 1, 1, 0.28}, 1};
        }

        SP<Render::ITexture> iconTexture(const std::string& windowClass, int px) {
            auto&      s   = state();
            const auto KEY = windowClass + "@" + std::to_string(px);
            if (const auto IT = s.icons.find(KEY); IT != s.icons.end())
                return IT->second;

            SP<Render::ITexture> texture;
            if (!s.iconSearch)
                s.iconSearch = icons::fromEnvironment();
            if (const auto PATH = icons::iconFor(windowClass, *s.iconSearch)) {
                Hyprgraphics::CImage image(*PATH, Vector2D{double(px), double(px)});
                if (image.success() && image.cairoSurface() && image.cairoSurface()->cairo())
                    texture = g_pHyprRenderer->createTexture(image.cairoSurface()->cairo());
            }
            s.icons[KEY] = texture; // a miss is remembered too
            return texture;
        }

        SP<Render::ITexture> titleTexture(const std::string& title, int px, int maxWidth) {
            auto&      s   = state();
            const auto KEY = std::to_string(px) + "|" + std::to_string(maxWidth) + "|" + title;
            if (const auto IT = s.titles.find(KEY); IT != s.titles.end())
                return IT->second;
            if (s.titles.size() > 256)
                s.titles.clear();
            auto texture = title.empty() ? nullptr : g_pHyprRenderer->renderText(title, TITLE_COLOUR, px, false, "", maxWidth, 500);
            s.titles[KEY] = texture;
            return texture;
        }

        void addTexture(Render::CRenderContext& ctx, const SP<Render::ITexture>& tex, const CBox& box, float alpha) {
            CTexPassElement::SRenderData data;
            data.tex = tex;
            data.box = box;
            data.a   = alpha;
            ctx.m_pass.add(makeUnique<CTexPassElement>(std::move(data)));
        }

        // A workspace's windows as cards where they sit on their monitor,
        // scaled into the tile: the app's icon and title, not the content,
        // which would be too small to read.
        void drawWindows(Render::CRenderContext& ctx, const Rect& tile, const PHLWORKSPACE& workspace, const PHLMONITOR& owner, double scale, float alpha) {
            const double K = tile.w / owner->m_size.x; // owner logical px -> tile logical px

            std::vector<PHLWINDOW> windows;
            for (const auto& w : Desktop::windowState()->windows())
                if (w && w->m_workspace == workspace && w->mapped() && !w->isHidden())
                    windows.push_back(w);
            // Floating windows lie on top of tiled ones.
            std::ranges::stable_partition(windows, [](const auto& w) { return !w->isFloating(); });

            for (const auto& w : windows) {
                const auto POS  = w->position(Desktop::View::IGeometric::GEOMETRIC_GOAL) - owner->m_position;
                const auto SIZE = w->size(Desktop::View::IGeometric::GEOMETRIC_GOAL);

                // In the tile, logical, clipped to it.
                double x0 = tile.x + POS.x * K, y0 = tile.y + POS.y * K;
                double x1 = x0 + SIZE.x * K, y1 = y0 + SIZE.y * K;
                x0 = std::max(x0, tile.x), y0 = std::max(y0, tile.y);
                x1 = std::min(x1, tile.x + tile.w), y1 = std::min(y1, tile.y + tile.h);
                if (x1 - x0 < 4 || y1 - y0 < 4)
                    continue;
                const Rect CARD{x0, y0, x1 - x0, y1 - y0};
                const auto BOX   = pixels(CARD, scale);
                const int  ROUND = int(std::round(std::min(ROUNDING, std::min(CARD.w, CARD.h) / 2) * scale));

                CRectPassElement::SRectData fill;
                fill.box   = BOX;
                fill.color = CARD_FILL.modifyA(CARD_FILL.a * alpha);
                fill.round = ROUND;
                ctx.m_pass.add(makeUnique<CRectPassElement>(fill));

                CBorderPassElement::SBorderData border;
                border.box        = BOX;
                border.grad1      = Config::CGradientValueData{CARD_BORDER.modifyA(CARD_BORDER.a * alpha)};
                border.round      = ROUND;
                border.borderSize = std::max(1, int(std::round(scale)));
                ctx.m_pass.add(makeUnique<CBorderPassElement>(border));

                // The icon in the middle, the title under it if there is room.
                const double ICON      = std::clamp(std::min(CARD.w, CARD.h) * ICON_SHARE, ICON_MIN, ICON_MAX);
                const bool   FITS_ICON = ICON + 2 * CARD_PADDING <= std::min(CARD.w, CARD.h);
                const bool   HAS_ROOM  = FITS_ICON && ICON + TITLE_GAP + TITLE_PX * 1.4 + 2 * CARD_PADDING <= CARD.h && CARD.w >= 40;
                const auto   ICON_TEX  = FITS_ICON ? iconTexture(w->metadata().appID().empty() ? w->metadata().initialAppID() : w->metadata().appID(), int(std::round(ICON * scale))) : nullptr;
                const auto   TITLE_TEX = HAS_ROOM ? titleTexture(w->metadata().title(), int(std::round(TITLE_PX * scale)), int((CARD.w - 2 * CARD_PADDING) * scale)) : nullptr;

                const double TITLE_H  = TITLE_TEX ? TITLE_TEX->m_size.y / scale : 0;
                const double ICON_H   = ICON_TEX ? ICON : 0;
                const double CONTENT  = ICON_H + (ICON_TEX && TITLE_TEX ? TITLE_GAP : 0) + TITLE_H;
                double       cy       = CARD.y + (CARD.h - CONTENT) / 2;
                if (ICON_TEX) {
                    addTexture(ctx, ICON_TEX, pixels({CARD.x + (CARD.w - ICON) / 2, cy, ICON, ICON}, scale), alpha);
                    cy += ICON + TITLE_GAP;
                }
                if (TITLE_TEX) {
                    const double W = TITLE_TEX->m_size.x / scale;
                    addTexture(ctx, TITLE_TEX, pixels({CARD.x + (CARD.w - W) / 2, cy, W, TITLE_H}, scale), alpha);
                }
            }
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
            const double ZOOM  = s.zoom ? std::clamp(double(s.zoom->value()), 0.0, 1.0) : 1.0;
            const Rect   SCREEN{0, 0, monitor->m_size.x, monitor->m_size.y};
            const auto*  FOCUS = tileOf(s.focus);

            CRectPassElement::SRectData dim;
            dim.box   = {0, 0, monitor->m_transformedSize.x, monitor->m_transformedSize.y};
            dim.color = CHyprColor{0, 0, 0, float(DIM * ZOOM)};
            ctx.m_pass.add(makeUnique<CRectPassElement>(dim));

            for (const auto& t : s.tiles) {
                // Empty cells keep their place in the grid, unseen.
                if (!t.tile.exists)
                    continue;
                const Rect TILE = FOCUS ? zoomed(t.tile.box, FOCUS->tile.box, SCREEN, ZOOM) : t.tile.box;
                // Off screen while zoomed in: nothing to draw.
                if (TILE.x >= SCREEN.w || TILE.y >= SCREEN.h || TILE.x + TILE.w <= 0 || TILE.y + TILE.h <= 0)
                    continue;
                const auto BOX       = pixels(TILE, SCALE);
                const bool IS_FOCUS  = FOCUS == &t;
                const int  ROUND     = int(std::round(ROUNDING * SCALE * ZOOM));
                const auto WORKSPACE = t.workspace.lock();
                const auto OWNER     = t.owner.lock();

                CRectPassElement::SRectData fill;
                fill.box   = BOX;
                fill.color = CHyprColor{1, 1, 1, float(TILE_FILL * ZOOM)};
                fill.round = ROUND;
                fill.blur  = true;
                ctx.m_pass.add(makeUnique<CRectPassElement>(fill));

                // While zooming, the workspace zoomed from or into is itself,
                // live, and its cards come up over the windows as it shrinks.
                float cards = 1.F;
                if (IS_FOCUS && ZOOM < 1.0 && WORKSPACE && OWNER == monitor) {
                    const float SCALE_TO_TILE = float(BOX.w / monitor->m_transformedSize.x);
                    s.drawingTile             = true;
                    (renderer->*RENDER_CLIENTS)(ctx, monitor, WORKSPACE, NOW, Render::eSceneMode::WORKSPACE_WINDOWS, Vector2D{BOX.x, BOX.y} / SCALE_TO_TILE, SCALE_TO_TILE);
                    s.drawingTile = false;
                    const double T = std::clamp((ZOOM - 0.25) / 0.6, 0.0, 1.0);
                    cards          = float(T * T * (3 - 2 * T));
                }
                if (WORKSPACE && OWNER && OWNER->m_size.x > 0 && cards > 0.F)
                    drawWindows(ctx, TILE, WORKSPACE, OWNER, SCALE, cards);

                const auto                     STYLE = borderOf(t);
                CBorderPassElement::SBorderData border;
                border.box        = BOX;
                border.grad1      = Config::CGradientValueData{STYLE.colour.modifyA(STYLE.colour.a * ZOOM)};
                border.round      = ROUND;
                border.borderSize = std::max(1, int(std::round(STYLE.width * SCALE)));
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
            // The shortcut again while zooming out: straight back in.
            if (!fullyOpen()) {
                if (key == KEY_ESC || key == KEY_TAB)
                    close(std::nullopt);
                return true;
            }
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

        // Quick off the mark, a long soft landing.
        const auto CURVE = [] { Animation::mgr()->addBezierWithName(ZOOM_CURVE, {0.16, 1.0}, {0.3, 1.0}); };
        CURVE();
        s.reloaded                  = Event::bus()->m_events.config.reloaded.listen(CURVE);
        s.zoomCurve                 = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
        s.zoomCurve->overridden     = true;
        s.zoomCurve->internalBezier = ZOOM_CURVE;
        s.zoomCurve->internalSpeed  = ZOOM_SPEED;
        s.zoomCurve->internalEnabled = 1;
        s.zoomCurve->pValues        = s.zoomCurve;
        Animation::mgr()->createAnimation(0.F, s.zoom, s.zoomCurve, AVARDAMAGE_NONE);
        s.zoom->setUpdateCallback([](auto) {
            if (const auto MONITOR = state().monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
        });
        s.zoom->setCallbackOnEnd(
            [](auto) {
                if (state().closing)
                    finish();
            },
            false);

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
            if (!s.open || s.drawing || e.stage != RENDER_POST_WINDOWS || !e.context || !e.monitor)
                return;
            // Guarded: drawing layers again might fire render events again.
            s.drawing = true;
            draw(e.context->get(), e.monitor);
            s.drawing = false;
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
            if (e.state == WL_POINTER_BUTTON_STATE_PRESSED && e.button == BTN_LEFT && fullyOpen())
                clickAt(g_pInputManager->getMouseCoordsInternal());
        });

        s.move = Event::bus()->m_events.input.mouse.move.listen([](const Vector2D& pos, Event::SCallbackInfo&) {
            auto& s = state();
            if (!fullyOpen())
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
        if (s.open)
            finish();
        s.render.reset();
        s.key.reset();
        s.button.reset();
        s.move.reset();
        s.monitorRemoved.reset();
        s.reloaded.reset();
        if (s.zoom) {
            s.zoom->resetAllCallbacks();
            s.zoom.reset();
        }
        if (s.refresh) {
            g_pEventLoopManager->removeTimer(s.refresh);
            s.refresh.reset();
        }
    }

    void overview::toggle() {
        if (state().open)
            close(std::nullopt); // ignored if already closing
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
        if (!fullyOpen())
            return;
        close(tileUnder(global)); // a click off the tiles just closes
    }

}
