#include "overview.hpp"
#include "glow.hpp"
#include "icons.hpp"
#include "overview_layout.hpp"
#include "settings.hpp"
#include "workspaces.hpp"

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
#include <hyprland/src/desktop/state/GlobalWindowController.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>

#include <hyprgraphics/image/Image.hpp>

#include <linux/input-event-codes.h>

#include <cairo/cairo.h>

#include <algorithm>
#include <chrono>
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
        const CHyprColor TITLE_COLOUR{1, 1, 1, 0.88};
        constexpr double ICON_SHARE = 0.5; // of the card's shorter side
        constexpr double ICON_MIN = 14, ICON_MAX = 80;
        constexpr double TITLE_PX = 22, TITLE_GAP = 8, CARD_PADDING = 8;
        // The selection: a ring around the tile, clear of it, that glides
        // from tile to tile like jelly (see jellyCorners), 150 ms in all.
        constexpr double RING_GAP = 5, RING_WIDTH = 3;
        constexpr const char* RING_CURVE = "hyprplaneOverviewRing";
        constexpr float       RING_SPEED = 1.5F;
        // Two workspaces trading places: on the zoom's curve, quicker.
        constexpr float       SWAP_SPEED = 2.6F;
        // A deleted workspace's tile sinks away: shrinking this much, fading out.
        constexpr const char* VANISH_CURVE  = "hyprplaneOverviewVanish";
        constexpr float       VANISH_SPEED  = 2.2F;
        constexpr double      VANISH_SHRINK = 0.22;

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
            // The ring glides from ringFrom to ringTo as ringMove, a plain
            // clock, goes 0..1; corners of the tile's box, in layout space.
            Corners                        ringFrom{}, ringTo{};
            PHLANIMVAR<float>              ringMove;
            SP<Render::ITexture>           ringTexture;
            std::string                    ringTextureKey;
            SP<Hyprutils::Animation::SAnimationPropertyConfig> ringCurve;
            // Tiles gliding to new places (workspaces moved): from these
            // boxes, by workspace, as swap goes 0..1.
            std::unordered_map<WorkspaceNumber, Rect>          slideFrom;
            PHLANIMVAR<float>                                  swap;
            SP<Hyprutils::Animation::SAnimationPropertyConfig> swapCurve;
            // A deleted workspace: its tile sinks away as vanish goes 0..1,
            // then the matrix closes up; hidden till the overview closes
            // (windows asking to save first may still be there).
            std::optional<WorkspaceNumber>                     dying;
            std::vector<WorkspaceNumber>                       hidden;
            PHLANIMVAR<float>                                  vanish;
            // Sunk: its windows asked to close; waiting a little for them
            // to go before the matrix closes up.
            SP<CEventLoopTimer>                                closeWait;
            int                                                waited = 0;
            SP<Hyprutils::Animation::SAnimationPropertyConfig> vanishCurve;
            std::vector<STile>             tiles;   // in the monitor's logical coordinates
            std::optional<WorkspaceNumber> current, selected;
            Vector2D                       laidOutFor; // the monitor size the tiles were laid out for
            // Textures by what they show; dropped on close.
            std::unordered_map<std::string, SP<Render::ITexture>> icons, titles;
            std::optional<icons::SSearch>                         iconSearch;
            bool                                                  drawing = false, drawingTile = false;
            // A pinch holding the zoom, and how fast it was moving it.
            bool                pinching = false, pinchFromOpen = false;
            double              pinchZoomNow = 0, pinchVelocity = 0;
            Time::steady_tp     pinchLast;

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

        // Keys work from the start of zooming out; the pointer once the
        // tiles are about where they will be.
        bool taking() {
            const auto& s = state();
            return s.open && !s.closing;
        }

        bool fullyOpen() {
            const auto& s = state();
            return taking() && s.zoom && s.zoom->value() >= 0.92F;
        }

        Rect mixRect(const Rect& a, const Rect& b, double t) {
            return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t};
        }

        // Where a tile is drawn: its place, or on the way there.
        Rect drawnBox(const STile& t) {
            const auto& s = state();
            const double K = s.swap ? std::clamp(double(s.swap->value()), 0.0, 1.0) : 1.0;
            if (K < 1.0)
                if (const auto IT = s.slideFrom.find(t.tile.id); IT != s.slideFrom.end())
                    return mixRect(IT->second, t.tile.box, K);
            return t.tile.box;
        }

        Corners ringNow() {
            const auto& s = state();
            // The selected tile gliding to its new place: the ring goes with it.
            if (s.swap && s.swap->value() < 1.F)
                if (const auto* T = tileOf(s.selected))
                    return cornersOf(drawnBox(*T));
            return jellyCorners(s.ringFrom, s.ringTo, s.ringMove ? s.ringMove->value() : 1.0);
        }

        void select(std::optional<WorkspaceNumber> id, bool glide = true) {
            auto&       s    = state();
            const auto* TILE = tileOf(id);
            if (!TILE)
                return;
            s.selected = id;
            s.ringFrom = glide ? ringNow() : cornersOf(TILE->tile.box);
            s.ringTo   = cornersOf(TILE->tile.box);
            if (s.ringMove) {
                s.ringMove->setValueAndWarp(glide ? 0.F : 1.F);
                *s.ringMove = 1.F;
            }
            damageAll();
        }

        // The end of zooming back in: nothing of the overview is left.
        void finish() {
            auto& s = state();
            // Closed mid-delete, before its windows were asked: ask now.
            if (s.dying && s.vanish && s.vanish->value() < 1.F) {
                if (const auto* T = tileOf(s.dying); T && T->workspace.lock()) {
                    const auto             WS = T->workspace.lock();
                    std::vector<PHLWINDOW> windows;
                    for (const auto& w : Desktop::windowState()->windows())
                        if (w && w->m_workspace == WS)
                            windows.push_back(w);
                    for (const auto& w : windows)
                        (void)Config::Actions::closeWindow(w);
                }
            }
            s.open    = false;
            s.closing = false;
            if (s.refresh)
                s.refresh->updateTimeout(std::nullopt);
            damageAll();
            s.tiles.clear();
            s.slideFrom.clear();
            s.hidden.clear();
            s.dying.reset();
            if (s.closeWait)
                s.closeWait->updateTimeout(std::nullopt);
            s.monitor.reset();
            s.focus.reset();
            s.icons.clear();
            s.titles.clear();
            s.ringTexture.reset();
            s.ringTextureKey.clear();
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
            // Already in (a pinch can bring it all the way): assigning the
            // goal it has would start no animation, and nothing would ever
            // end the overview, which keeps swipes off while it lasts.
            if (!tileOf(s.focus) || !s.zoom || !MONITOR || s.zoom->value() <= 0.004F) {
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
                // Emptied and not on screen: on its way out (Hyprland drops it).
                if (WS->getWindowCount() == 0 && OWNER->m_activeWorkspace != WS)
                    continue;
                if (std::ranges::find(s.hidden, *ID) != s.hidden.end())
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
            if (g_pSessionLockManager->isSessionLocked())
                return;
            if (s.open && s.closing) {
                // Again while zooming back in: back out from where it is.
                const auto MONITOR = s.monitor.lock();
                if (MONITOR && MONITOR == Desktop::focusState()->monitor() && s.zoom) {
                    s.closing = false;
                    s.current = MONITOR->m_activeWorkspace ? MONITOR->m_activeWorkspace->numberedID() : std::nullopt;
                    select(s.current, false);
                    *s.zoom = 1.F;
                    if (s.refresh)
                        s.refresh->updateTimeout(REFRESH);
                    return;
                }
                finish();
            }
            if (s.open)
                return;

            const auto MONITOR = Desktop::focusState()->monitor();
            if (!MONITOR || !MONITOR->m_enabled)
                return;

            layout(MONITOR);
            if (s.tiles.empty())
                return;

            s.monitor  = MONITOR;
            s.current  = MONITOR->m_activeWorkspace ? MONITOR->m_activeWorkspace->numberedID() : std::nullopt;
            s.focus    = s.current;
            s.open     = true;
            s.selected.reset();
            select(s.current, false);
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
            if (t.tile.id == state().current)
                return {CHyprColor{1, 1, 1, 0.38}, 1};
            return {CHyprColor{1, 1, 1, 0.14}, 1};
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

                // The icon in the middle, the title under it if there is room.
                const double ICON      = std::clamp(std::min(CARD.w, CARD.h) * ICON_SHARE, ICON_MIN, ICON_MAX);
                const bool   FITS_ICON = ICON + 2 * CARD_PADDING <= std::min(CARD.w, CARD.h);
                const bool   HAS_ROOM  = FITS_ICON && ICON + TITLE_GAP + TITLE_PX * 1.4 + 2 * CARD_PADDING <= CARD.h && CARD.w >= 80;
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

        // Another monitor, while zooming: its workspace's windows travel
        // to that workspace's tile on the overview's monitor, shrinking on
        // the way, rather than vanish. (Out of its screen before long.)
        void drawLeaving(Render::CRenderContext& ctx, const PHLMONITOR& monitor, const Time::steady_tp& now) {
            auto&      s       = state();
            const auto HOME    = s.monitor.lock();
            const auto WS      = monitor->m_activeWorkspace;
            const auto ZOOM    = s.zoom ? std::clamp(double(s.zoom->value()), 0.0, 1.0) : 1.0;
            const auto ID      = WS ? WS->numberedID() : std::nullopt;
            const auto* TILE   = tileOf(ID);
            const auto* FOCUS  = tileOf(s.focus);
            if (!HOME || !WS || !TILE || ZOOM >= 1.0 || monitor->m_transformedSize.x <= 0)
                return;

            const Rect HOME_SCREEN{0, 0, HOME->m_size.x, HOME->m_size.y};
            const Rect ON_HOME = FOCUS ? zoomed(TILE->tile.box, FOCUS->tile.box, HOME_SCREEN, ZOOM) : TILE->tile.box;
            // Both in global coordinates, then this monitor's.
            const Rect FROM{monitor->m_position.x, monitor->m_position.y, monitor->m_size.x, monitor->m_size.y};
            const Rect TO{HOME->m_position.x + ON_HOME.x, HOME->m_position.y + ON_HOME.y, ON_HOME.w, ON_HOME.h};
            const auto T     = mixRect(FROM, TO, ZOOM);
            const auto LOCAL = Rect{T.x - monitor->m_position.x, T.y - monitor->m_position.y, T.w, T.h};
            if (LOCAL.x >= monitor->m_size.x || LOCAL.y >= monitor->m_size.y || LOCAL.x + LOCAL.w <= 0 || LOCAL.y + LOCAL.h <= 0)
                return;

            ctx.m_data.noSimplify     = true;
            const auto  BOX           = pixels(LOCAL, monitor->m_scale);
            const float SCALE_TO_TILE = float(BOX.w / monitor->m_transformedSize.x);
            s.drawingTile             = true;
            (g_pHyprRenderer.get()->*RENDER_CLIENTS)(ctx, monitor, WS, now, Render::eSceneMode::WORKSPACE_WINDOWS, Vector2D{BOX.x, BOX.y} / SCALE_TO_TILE, SCALE_TO_TILE);
            s.drawingTile = false;
        }

        // The ring, drawn by hand: Hyprland's borders are for upright boxes,
        // and this one stretches. Its path is the corners pulled in by the
        // radius, stroked with round joins: exact rounding at any shape.
        void drawRing(Render::CRenderContext& ctx, const STile* focus, const Rect& screen, double zoom, double scale) {
            auto&        s      = state();
            const double OUTSET = RING_GAP + RING_WIDTH;
            const double RADIUS = (ROUNDING * zoom + OUTSET) * scale; // outer, px
            const double INNER  = RADIUS - RING_WIDTH * scale;

            // The tile's corners where the zoom puts them, pushed out, in px.
            const auto CORNERS = ringNow();
            Corners    px{};
            constexpr double SIGN[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            for (size_t i = 0; i < 4; i++) {
                auto p = CORNERS[i];
                if (focus) {
                    const auto Z = zoomed(Rect{p.x, p.y, 0, 0}, focus->tile.box, screen, zoom);
                    p            = {Z.x, Z.y};
                }
                px[i] = {(p.x + SIGN[i][0] * OUTSET) * scale, (p.y + SIGN[i][1] * OUTSET) * scale};
            }
            double x0 = px[0].x, y0 = px[0].y, x1 = x0, y1 = y0;
            for (const auto& p : px)
                x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
            x0 = std::floor(x0) - 2, y0 = std::floor(y0) - 2, x1 = std::ceil(x1) + 2, y1 = std::ceil(y1) + 2;
            const int W = int(x1 - x0), H = int(y1 - y0);
            if (W <= 4 || H <= 4 || W > 16384 || H > 16384)
                return;

            const auto ACCENT = accentColour();
            std::string key   = std::to_string(W) + "x" + std::to_string(H) + "|" + std::to_string(int(RADIUS * 4)) + "|" + std::to_string(ACCENT.getAsHex());
            for (const auto& p : px)
                key += "|" + std::to_string(int(std::round((p.x - x0) * 4))) + "," + std::to_string(int(std::round((p.y - y0) * 4)));

            if (key != s.ringTextureKey || !s.ringTexture) {
                auto* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
                auto* cr      = cairo_create(surface);
                cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
                // The corners pulled in by the radius, toward the middle.
                const auto PATH = [&](double r) {
                    cairo_new_path(cr);
                    for (size_t i = 0; i < 4; i++) {
                        const double X = px[i].x - x0 - SIGN[i][0] * r, Y = px[i].y - y0 - SIGN[i][1] * r;
                        i == 0 ? cairo_move_to(cr, X, Y) : cairo_line_to(cr, X, Y);
                    }
                    cairo_close_path(cr);
                };
                // The whole rounded shape, then its inside taken out.
                cairo_set_source_rgba(cr, ACCENT.r, ACCENT.g, ACCENT.b, ACCENT.a);
                PATH(RADIUS);
                cairo_set_line_width(cr, 2 * RADIUS);
                cairo_stroke_preserve(cr);
                cairo_fill(cr);
                cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
                PATH(RADIUS);
                cairo_set_line_width(cr, 2 * std::max(INNER, 0.0));
                if (INNER > 0)
                    cairo_stroke_preserve(cr);
                // The inner edge sits RING_WIDTH in from the outer one.
                cairo_new_path(cr);
                for (size_t i = 0; i < 4; i++) {
                    const double X = px[i].x - x0 - SIGN[i][0] * RADIUS, Y = px[i].y - y0 - SIGN[i][1] * RADIUS;
                    i == 0 ? cairo_move_to(cr, X, Y) : cairo_line_to(cr, X, Y);
                }
                cairo_close_path(cr);
                cairo_fill(cr);
                cairo_surface_flush(surface);
                s.ringTexture    = g_pHyprRenderer->createTexture(surface);
                s.ringTextureKey = key;
                cairo_destroy(cr);
                cairo_surface_destroy(surface);
            }

            CTexPassElement::SRenderData data;
            data.tex = s.ringTexture;
            data.box = {x0, y0, double(W), double(H)};
            data.a   = float(zoom * zoom);
            ctx.m_pass.add(makeUnique<CTexPassElement>(std::move(data)));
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
            if (monitor != s.monitor.lock()) {
                drawLeaving(ctx, monitor, NOW);
                return;
            }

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
                Rect TILE = FOCUS ? zoomed(drawnBox(t), FOCUS->tile.box, SCREEN, ZOOM) : drawnBox(t);
                // Sinking away: smaller about its middle, fading.
                float fade = 1.F;
                if (s.dying == t.tile.id && s.vanish) {
                    const double V = std::clamp(double(s.vanish->value()), 0.0, 1.0);
                    const double K = 1.0 - VANISH_SHRINK * V;
                    TILE           = {TILE.x + TILE.w * (1 - K) / 2, TILE.y + TILE.h * (1 - K) / 2, TILE.w * K, TILE.h * K};
                    fade           = float(1.0 - V);
                    if (fade <= 0.F)
                        continue;
                }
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
                fill.color = CHyprColor{1, 1, 1, float(TILE_FILL * ZOOM) * fade};
                fill.round = ROUND;
                fill.blur  = true;
                // The frost comes up with the zoom: at the start the tile is
                // the screen, and full blur there at once would be a jump.
                fill.blurA = float(ZOOM);
                ctx.m_pass.add(makeUnique<CRectPassElement>(fill));

                // Zooming out: the cards at once (in the first few frames),
                // the windows' content gone. Zooming back in: the workspace
                // is itself, live, the cards giving way to it as it grows,
                // so the real windows take over where it lands.
                float cards = 1.F;
                if (IS_FOCUS && ZOOM < 1.0 && !s.closing) {
                    const double T = std::clamp(ZOOM / 0.12, 0.0, 1.0);
                    cards          = float(T * T * (3 - 2 * T));
                } else if (IS_FOCUS && ZOOM < 1.0 && WORKSPACE && OWNER == monitor) {
                    const float SCALE_TO_TILE = float(BOX.w / monitor->m_transformedSize.x);
                    s.drawingTile             = true;
                    (renderer->*RENDER_CLIENTS)(ctx, monitor, WORKSPACE, NOW, Render::eSceneMode::WORKSPACE_WINDOWS, Vector2D{BOX.x, BOX.y} / SCALE_TO_TILE, SCALE_TO_TILE);
                    s.drawingTile = false;
                    const double T = std::clamp((ZOOM - 0.25) / 0.6, 0.0, 1.0);
                    cards          = float(T * T * (3 - 2 * T));
                }
                if (WORKSPACE && OWNER && OWNER->m_size.x > 0 && cards > 0.F)
                    drawWindows(ctx, TILE, WORKSPACE, OWNER, SCALE, cards * fade);

                const auto                     STYLE = borderOf(t);
                CBorderPassElement::SBorderData border;
                border.box        = BOX;
                border.grad1      = Config::CGradientValueData{STYLE.colour.modifyA(STYLE.colour.a * ZOOM * fade)};
                border.round      = ROUND;
                border.borderSize = STYLE.width; // logical: Hyprland scales it
                ctx.m_pass.add(makeUnique<CBorderPassElement>(border));
            }

            if (s.selected && tileOf(s.selected))
                drawRing(ctx, FOCUS, SCREEN, ZOOM, SCALE);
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
            if (const auto NEXT = neighbourTile(plainTiles(), *s.selected, direction))
                select(NEXT);
        }

        // The selected workspace one cell over, trading places with the
        // workspace there: every window of each goes to the other, and you
        // stay with the one you moved. Within its own monitor's rows.
        void moveSelected(Direction direction) {
            auto&       s    = state();
            const auto* FROM = tileOf(s.selected);
            if (!FROM)
                return;
            const auto A       = FROM->workspace.lock();
            const auto OWNER   = FROM->owner.lock();
            const auto MONITOR = s.monitor.lock();
            if (!A || !OWNER || !MONITOR)
                return;

            const auto  AXIS     = direction == Direction::Left || direction == Direction::Right ? Axis::Horizontal : Axis::Vertical;
            const int   STEP     = direction == Direction::Left || direction == Direction::Up ? -1 : +1;
            const auto& SETTINGS = settings();
            const auto  ID_A     = *s.selected;
            const auto  ID_B     = neighbor(ID_A, AXIS, STEP, SETTINGS.scheme, SETTINGS.bounds);
            const auto  CELL_A   = cellOf(ID_A, SETTINGS.scheme);
            const auto  CELL_B   = ID_B ? cellOf(*ID_B, SETTINGS.scheme) : std::nullopt;
            if (!CELL_A || !CELL_B || (CELL_A->row == 0) != (CELL_B->row == 0))
                return;

            auto B = findWorkspace(*ID_B, OWNER);
            if (B && B->m_monitor.lock() != OWNER)
                return;
            if (!B)
                B = State::Workspace::state()->create(targetOf(*ID_B, OWNER), OWNER);
            if (!B)
                return;

            // Where everything is drawn now, to glide from.
            std::unordered_map<WorkspaceNumber, Rect> from;
            Rect                                      boxB = FROM->tile.box;
            for (const auto& t : s.tiles) {
                if (t.tile.exists)
                    from[t.tile.id] = drawnBox(t);
                if (t.tile.row == CELL_B->row && t.tile.col == CELL_B->col)
                    boxB = t.tile.box;
            }
            const Rect BOX_A = from.contains(ID_A) ? from[ID_A] : FROM->tile.box;

            std::vector<PHLWINDOW> ofA, ofB;
            for (const auto& w : Desktop::windowState()->windows()) {
                if (!w)
                    continue;
                if (w->m_workspace == A)
                    ofA.push_back(w);
                else if (w->m_workspace == B)
                    ofB.push_back(w);
            }
            for (const auto& w : ofA)
                Desktop::globalWindowController()->moveWindowToWorkspace(w, B);
            for (const auto& w : ofB)
                Desktop::globalWindowController()->moveWindowToWorkspace(w, A);

            // The one on screen keeps its windows on screen.
            if (OWNER->m_activeWorkspace == A)
                switchNow(OWNER, B);
            else if (OWNER->m_activeWorkspace == B)
                switchNow(OWNER, A);
            const auto TRADE = [&](std::optional<WorkspaceNumber>& id) {
                if (id == ID_A)
                    id = *ID_B;
                else if (id == *ID_B)
                    id = ID_A;
            };
            TRADE(s.current);
            TRADE(s.focus);

            layout(MONITOR);
            from[*ID_B] = BOX_A;
            from[ID_A]  = boxB;
            s.slideFrom = std::move(from);
            if (s.swap) {
                s.swap->setValueAndWarp(0.F);
                *s.swap = 1.F;
            }
            s.selected = *ID_B;
            if (const auto* T = tileOf(s.selected)) {
                s.ringFrom = s.ringTo = cornersOf(T->tile.box);
                if (s.ringMove)
                    s.ringMove->setValueAndWarp(1.F);
            }
            damageAll();
        }

        // The deleted tile has sunk away: the matrix closes up without it,
        // every tile gliding to its new place. If it was on screen, its
        // monitor goes to the tile now selected.
        void vanished() {
            auto& s = state();
            if (!s.dying)
                return;
            const auto ID      = *s.dying;
            const auto MONITOR = s.monitor.lock();
            s.dying.reset();
            if (!MONITOR)
                return;

            std::unordered_map<WorkspaceNumber, Rect> from;
            PHLWORKSPACE                              gone;
            PHLMONITOR                                owner;
            for (const auto& t : s.tiles) {
                if (!t.tile.exists)
                    continue;
                from[t.tile.id] = drawnBox(t);
                if (t.tile.id == ID) {
                    gone  = t.workspace.lock();
                    owner = t.owner.lock();
                }
            }
            const auto& SCHEME = settings().scheme;
            const auto  CELL   = cellOf(ID, SCHEME);
            // Gone already is fine: Hyprland drops a workspace off screen as
            // soon as its last window closes.
            if (!owner || !CELL) {
                layout(MONITOR);
                damageAll();
                return;
            }
            const bool WAS_ACTIVE = gone && owner->m_activeWorkspace == gone;

            // Closed for good: the rest of its row closes up, each workspace
            // one column left. Still a window there (one asking to save
            // first): the cell stays, hidden, so nothing mixes with it.
            std::vector<std::pair<WorkspaceNumber, WorkspaceNumber>> moved; // old, new
            PHLWORKSPACE                                             activeNow;
            if (!gone || gone->getWindowCount() == 0) {
                std::vector<const STile*> after;
                for (const auto& t : s.tiles)
                    if (t.tile.exists && t.tile.row == CELL->row && t.tile.col > CELL->col && t.owner.lock() == owner)
                        after.push_back(&t);
                std::ranges::sort(after, {}, [](const STile* t) { return t->tile.col; });
                int col = CELL->col;
                for (const auto* t : after) {
                    const auto OLD = t->workspace.lock();
                    if (!OLD)
                        continue;
                    const auto NEW_ID = idOf({.row = CELL->row, .col = col}, SCHEME);
                    auto       to     = findWorkspace(NEW_ID, owner);
                    if (!to)
                        to = State::Workspace::state()->create(targetOf(NEW_ID, owner), owner);
                    if (!to)
                        break;
                    std::vector<PHLWINDOW> windows;
                    for (const auto& w : Desktop::windowState()->windows())
                        if (w && w->m_workspace == OLD)
                            windows.push_back(w);
                    for (const auto& w : windows)
                        Desktop::globalWindowController()->moveWindowToWorkspace(w, to);
                    if (owner->m_activeWorkspace == OLD)
                        activeNow = to;
                    moved.emplace_back(t->tile.id, NEW_ID);
                    col++;
                }
            } else
                s.hidden.push_back(ID);

            const auto MAP = [&](std::optional<WorkspaceNumber> id) -> std::optional<WorkspaceNumber> {
                for (const auto& [o, n] : moved)
                    if (id == o)
                        return n;
                return id;
            };
            s.selected = MAP(s.selected);

            // The screen: still on what it showed, or, if that was the one
            // deleted, on the tile now selected.
            if (WAS_ACTIVE && s.selected && *s.selected != ID) {
                const auto* NEXT = tileOf(s.selected);
                const auto  WS   = findWorkspace(*s.selected, owner);
                if (WS && (!NEXT || NEXT->owner.lock() == owner))
                    activeNow = WS;
            }
            if (WAS_ACTIVE && s.selected && *s.selected == ID && !moved.empty())
                activeNow = gone; // the next one moved into its cell
            if (activeNow && owner->m_activeWorkspace != activeNow)
                switchNow(owner, activeNow);

            if (s.current == ID && WAS_ACTIVE)
                if (const auto N = activeNow ? activeNow->numberedID() : std::nullopt)
                    s.current = WorkspaceNumber(*N);
            else
                s.current = MAP(s.current);
            s.focus = s.focus == ID ? s.current : MAP(s.focus);

            std::unordered_map<WorkspaceNumber, Rect> glide = from;
            glide.erase(ID);
            for (const auto& [o, n] : moved)
                glide.erase(o);
            for (const auto& [o, n] : moved)
                glide[n] = from[o];

            layout(MONITOR);
            s.slideFrom = std::move(glide);
            if (s.swap) {
                s.swap->setValueAndWarp(0.F);
                *s.swap = 1.F;
            }
            if (const auto* T = tileOf(s.selected)) {
                s.ringFrom = s.ringTo = cornersOf(T->tile.box);
                if (s.ringMove)
                    s.ringMove->setValueAndWarp(1.F);
            } else
                s.selected.reset();
            damageAll();
        }

        // The tile has sunk: its windows are asked to close now (their cards
        // went down with it), and the matrix closes up once they have gone,
        // or after a moment if one stays (asking to save first).
        constexpr auto CLOSE_POLL  = std::chrono::milliseconds(25);
        constexpr int  CLOSE_TRIES = 24; // 600 ms

        PHLWORKSPACE dyingWorkspace() {
            const auto* T = tileOf(state().dying);
            return T ? T->workspace.lock() : nullptr;
        }

        void sunk() {
            auto&      s  = state();
            const auto WS = dyingWorkspace();
            if (!WS) {
                vanished();
                return;
            }
            std::vector<PHLWINDOW> windows;
            for (const auto& w : Desktop::windowState()->windows())
                if (w && w->m_workspace == WS)
                    windows.push_back(w);
            for (const auto& w : windows)
                (void)Config::Actions::closeWindow(w);
            s.waited = 0;
            if (s.closeWait)
                s.closeWait->updateTimeout(CLOSE_POLL);
            else
                vanished();
        }

        // Delete: the selected workspace's tile sinks away while the ring
        // goes on to a neighbour; then its windows are closed.
        void deleteSelected() {
            auto&       s    = state();
            const auto* TILE = tileOf(s.selected);
            if (!TILE || s.dying || !s.vanish)
                return;
            const auto ID = TILE->tile.id;
            const auto WS = TILE->workspace.lock();
            if (!WS)
                return;

            // Where the selection goes: the next tile along, else back, else
            // the rows below or above.
            std::optional<WorkspaceNumber> next;
            for (const auto D : {Direction::Right, Direction::Left, Direction::Down, Direction::Up})
                if ((next = neighbourTile(plainTiles(), ID, D)))
                    break;

            s.dying = ID;
            s.vanish->setValueAndWarp(0.F);
            *s.vanish = 1.F;
            if (next)
                select(next);
            damageAll();
        }

        // Handles a key while open. Returns whether it is swallowed: every
        // key but modifiers is, so nothing types into a window you cannot see.
        bool onKey(uint32_t key, bool pressed, bool ctrl = false) {
            // Zooming back in, it is as good as closed: keys go on as usual,
            // the shortcut included, which turns it round.
            if (isModifier(key) || !taking())
                return false;
            if (!pressed)
                return true;
            // The shortcut again while zooming out: straight back in.
            if (!fullyOpen() && (key == KEY_ESC || key == KEY_TAB)) {
                close(std::nullopt);
                return true;
            }
            if (ctrl) {
                switch (key) {
                    case KEY_LEFT: moveSelected(Direction::Left); return true;
                    case KEY_RIGHT: moveSelected(Direction::Right); return true;
                    case KEY_UP: moveSelected(Direction::Up); return true;
                    case KEY_DOWN: moveSelected(Direction::Down); return true;
                    default: break;
                }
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
                case KEY_DELETE: deleteSelected(); break;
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
        s.reloaded                  = Event::bus()->m_events.config.reloaded.listen([] {
            Animation::mgr()->addBezierWithName(ZOOM_CURVE, {0.16, 1.0}, {0.3, 1.0});
            Animation::mgr()->addBezierWithName(RING_CURVE, {0.0, 0.0}, {1.0, 1.0});
            Animation::mgr()->addBezierWithName(VANISH_CURVE, {0.4, 0.0}, {0.8, 0.6});
        });
        s.zoomCurve                 = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
        s.zoomCurve->overridden     = true;
        s.zoomCurve->internalBezier = ZOOM_CURVE;
        s.zoomCurve->internalSpeed  = ZOOM_SPEED;
        s.zoomCurve->internalEnabled = 1;
        s.zoomCurve->pValues        = s.zoomCurve;
        Animation::mgr()->createAnimation(0.F, s.zoom, s.zoomCurve, AVARDAMAGE_NONE);
        s.zoom->setUpdateCallback([](auto) {
            // Done when it looks done: the curve's soft tail would keep the
            // overview (and its hold on input) for most of a second more.
            if (state().closing && state().zoom->value() < 0.004F) {
                finish();
                return;
            }
            damageAll();
        });

        const auto RING = [] { Animation::mgr()->addBezierWithName(RING_CURVE, {0.0, 0.0}, {1.0, 1.0}); };
        RING();
        s.ringCurve                  = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
        s.ringCurve->overridden      = true;
        s.ringCurve->internalBezier  = RING_CURVE;
        s.ringCurve->internalSpeed   = RING_SPEED;
        s.ringCurve->internalEnabled = 1;
        s.ringCurve->pValues         = s.ringCurve;
        Animation::mgr()->createAnimation(1.F, s.ringMove, s.ringCurve, AVARDAMAGE_NONE);
        s.ringMove->setUpdateCallback([](auto) {
            if (const auto MONITOR = state().monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
        });
        s.swapCurve                  = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
        s.swapCurve->overridden      = true;
        s.swapCurve->internalBezier  = ZOOM_CURVE;
        s.swapCurve->internalSpeed   = SWAP_SPEED;
        s.swapCurve->internalEnabled = 1;
        s.swapCurve->pValues         = s.swapCurve;
        Animation::mgr()->createAnimation(1.F, s.swap, s.swapCurve, AVARDAMAGE_NONE);

        // Sinks: slow to start, then gone.
        const auto VANISH = [] { Animation::mgr()->addBezierWithName(VANISH_CURVE, {0.4, 0.0}, {0.8, 0.6}); };
        VANISH();
        s.vanishCurve                  = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
        s.vanishCurve->overridden      = true;
        s.vanishCurve->internalBezier  = VANISH_CURVE;
        s.vanishCurve->internalSpeed   = VANISH_SPEED;
        s.vanishCurve->internalEnabled = 1;
        s.vanishCurve->pValues         = s.vanishCurve;
        Animation::mgr()->createAnimation(0.F, s.vanish, s.vanishCurve, AVARDAMAGE_NONE);
        s.closeWait = makeShared<CEventLoopTimer>(
            std::nullopt,
            [](SP<CEventLoopTimer> self, void*) {
                auto&      s  = state();
                if (!s.dying)
                    return;
                const auto WS = dyingWorkspace();
                if (WS && WS->getWindowCount() > 0 && ++s.waited < CLOSE_TRIES) {
                    self->updateTimeout(CLOSE_POLL);
                    return;
                }
                vanished();
            },
            nullptr);
        g_pEventLoopManager->addTimer(s.closeWait);

        s.vanish->setUpdateCallback([](auto) {
            if (const auto MONITOR = state().monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
        });
        s.vanish->setCallbackOnEnd(
            [](auto) {
                if (state().dying && state().vanish->value() >= 1.F)
                    sunk();
            },
            false);
        s.swap->setUpdateCallback([](auto) {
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
                // A closing that is not moving would never end: end it.
                if (state().closing && state().zoom && !state().zoom->isBeingAnimated()) {
                    finish();
                    return;
                }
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
            const bool CTRL = (uint32_t(g_pInputManager->getModsFromAllKBs()) & uint32_t(Input::HL_MODIFIER_CTRL)) != 0;
            if (onKey(e.keycode, e.state == WL_KEYBOARD_KEY_STATE_PRESSED, CTRL))
                info.cancelled = true;
        });

        s.button = Event::bus()->m_events.input.mouse.button.listen([](const IPointer::SButtonEvent& e, Event::SCallbackInfo& info) {
            if (!taking())
                return;
            info.cancelled = true;
            if (e.state == WL_POINTER_BUTTON_STATE_PRESSED && e.button == BTN_LEFT && fullyOpen())
                clickAt(g_pInputManager->getMouseCoordsInternal());
        });

        s.move = Event::bus()->m_events.input.mouse.move.listen([](const Vector2D& pos, Event::SCallbackInfo&) {
            auto& s = state();
            if (!fullyOpen())
                return;
            if (const auto HOVER = tileUnder(pos); HOVER && HOVER != s.selected)
                select(HOVER);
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
        for (auto* var : {&s.zoom, &s.ringMove, &s.swap, &s.vanish}) {
            if (*var) {
                (*var)->resetAllCallbacks();
                var->reset();
            }
        }
        if (s.closeWait) {
            g_pEventLoopManager->removeTimer(s.closeWait);
            s.closeWait.reset();
        }
        if (s.refresh) {
            g_pEventLoopManager->removeTimer(s.refresh);
            s.refresh.reset();
        }
    }

    bool overview::pinchBegin() {
        auto& s = state();
        if (s.pinching || !s.zoom)
            return false;
        if (s.open && s.closing)
            return false;
        if (!s.open) {
            open();
            if (!s.open)
                return false;
            s.pinchFromOpen = false;
        } else {
            s.pinchFromOpen = true;
            // Spreading goes into the selection, where Enter would.
            const auto* TARGET = tileOf(s.selected);
            s.focus            = TARGET && TARGET->owner.lock() == s.monitor.lock() ? s.selected : s.current;
        }
        s.pinching      = true;
        s.pinchZoomNow  = s.pinchFromOpen ? 1.0 : 0.0;
        s.pinchVelocity = 0;
        s.pinchLast     = Time::steadyNow();
        s.zoom->setValueAndWarp(float(s.pinchZoomNow));
        damageAll();
        return true;
    }

    void overview::pinchUpdate(double scale) {
        auto& s = state();
        if (!s.pinching || !s.zoom)
            return;
        const double Z   = pinchZoom(s.pinchFromOpen, scale);
        const auto   NOW = Time::steadyNow();
        const double DT  = std::chrono::duration<double>(NOW - s.pinchLast).count();
        if (DT > 0.001) {
            // Smoothed: one event's speed is noisy.
            const double V  = (Z - s.pinchZoomNow) / DT;
            s.pinchVelocity = 0.6 * V + 0.4 * s.pinchVelocity;
            s.pinchLast     = NOW;
        }
        s.pinchZoomNow = Z;
        s.zoom->setValueAndWarp(float(Z));
        damageAll();
    }

    void overview::pinchEnd(bool cancelled) {
        auto& s = state();
        if (!s.pinching)
            return;
        s.pinching = false;
        // Fingers resting before lifting: no flick.
        if (std::chrono::duration<double>(Time::steadyNow() - s.pinchLast).count() > 0.1)
            s.pinchVelocity = 0;
        const bool OPEN = cancelled ? s.pinchFromOpen : pinchSettlesOpen(s.pinchZoomNow, s.pinchVelocity);
        if (OPEN) {
            *s.zoom = 1.F;
            return;
        }
        // Into the selection, as Enter; one on another monitor is focused there.
        close(s.pinchFromOpen ? s.selected : std::nullopt);
    }

    void overview::toggle() {
        if (taking())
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

    void overview::press(uint32_t keycode, bool ctrl) {
        if (!state().open)
            return;
        onKey(keycode, true, ctrl);
        onKey(keycode, false, ctrl);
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
