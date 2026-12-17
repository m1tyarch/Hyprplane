#include "hint.hpp"
#include "glow.hpp"
#include "glyph.hpp"
#include "overview.hpp"
#include "settings.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/Texture.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>

#include <cairo/cairo.h>

#include <algorithm>
#include <cmath>

namespace hyprplane {

    namespace {

        // How it looks: a glyph on a small disc, like a system HUD. While the
        // pull builds up, a dark disc with a ring filling around a white arrow;
        // at the threshold the disc fills with the border accent, the arrow
        // turns into a check, and the disc gives a little pop.
        constexpr double DIAMETER    = 56.0;  // logical px
        constexpr double MARGIN      = 12.0;  // logical px from the screen edge, at least
        constexpr double GLYPH_SCALE = 0.56;  // of the diameter
        constexpr double STROKE      = 0.075; // of the diameter
        constexpr double RING        = 0.05;  // ring width, of the diameter
        constexpr double DISC_ALPHA  = 0.38;  // dark disc, before the threshold
        constexpr double FILL_ALPHA  = 0.92;  // accent disc, after
        constexpr double TRACK_ALPHA = 0.18;  // the ring's unfilled part
        constexpr double GLYPH_ALPHA = 0.95;
        constexpr int    STEPS       = 120; // textures differ at most this finely

        // Its motions. Speeds are in tenths of a second, as in Hyprland.
        constexpr const char* EASE   = "hyprplaneHintEase";
        constexpr const char* LINEAR = "hyprplaneHintLinear";
        constexpr float       FADE_SPEED  = 1.5F; // 150 ms out on release
        constexpr float       TURN_SPEED  = 1.8F; // arrow <-> check
        constexpr float       POP_SPEED   = 2.6F; // the bump

        using AnimConfig = SP<Hyprutils::Animation::SAnimationPropertyConfig>;

        struct SState {
            PHLMONITORREF monitor;
            Edge          toward   = Edge::Top;
            double        gap      = 0;
            double        progress = 0;
            bool          armed    = false;

            PHLANIMVAR<float> alpha; // 1 while held, fades to 0 on release
            PHLANIMVAR<float> turn;  // 0 arrow .. 1 check, runs on its own clock
            PHLANIMVAR<float> pop;   // 0 .. 1 through the bump

            AnimConfig fade, turning, popping;

            // The last texture drawn, and what it was drawn for.
            SP<Render::ITexture> texture;
            int                  textureRing = -1, textureTurn = -1, textureSize = 0;
            Edge                 textureEdge = Edge::Top;
            CHyprColor           textureAccent;

            CHyprSignalListener render, reloaded;
        };

        SState& state() {
            static SState s;
            return s;
        }

        void defineCurves() {
            Animation::mgr()->addBezierWithName(EASE, {0.4, 0.0}, {0.2, 1.0});
            Animation::mgr()->addBezierWithName(LINEAR, {0.0, 0.0}, {1.0, 1.0});
        }

        AnimConfig curve(const char* name, float speed) {
            auto config             = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
            config->overridden      = true;
            config->internalBezier  = name;
            config->internalSpeed   = speed;
            config->internalEnabled = 1;
            config->pValues         = config;
            return config;
        }

        void damage() {
            if (const auto MONITOR = state().monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
        }

        double mix(double a, double b, double t) {
            return a + (b - a) * t;
        }

        // `size` px square, room for the pop: the disc itself is size / POP_PEAK.
        SP<Render::ITexture> paint(int size, double ring, double turn, Edge toward, const CHyprColor& accent) {
            auto*        surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
            auto*        cr      = cairo_create(surface);
            const double C       = size / 2.0;
            const double D       = size / POP_PEAK;

            cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
            cairo_paint(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

            // The disc: dark and see-through, filling with the accent.
            cairo_arc(cr, C, C, D / 2, 0, 2 * M_PI);
            cairo_set_source_rgba(cr, mix(0, accent.r, turn), mix(0, accent.g, turn), mix(0, accent.b, turn), mix(DISC_ALPHA, FILL_ALPHA, turn));
            cairo_fill(cr);

            // The ring: how far the pull has come. It gives way to the fill.
            const double RING_W = D * RING;
            const double RING_R = D / 2 - RING_W / 2 - D * 0.04;
            const double FADE   = 1.0 - turn;
            cairo_set_line_width(cr, RING_W);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            if (FADE > 0.01) {
                cairo_arc(cr, C, C, RING_R, 0, 2 * M_PI);
                cairo_set_source_rgba(cr, 1, 1, 1, TRACK_ALPHA * FADE);
                cairo_stroke(cr);
                if (ring > 0.005) {
                    cairo_arc(cr, C, C, RING_R, -M_PI / 2, -M_PI / 2 + 2 * M_PI * ring);
                    cairo_set_source_rgba(cr, 1, 1, 1, GLYPH_ALPHA * FADE);
                    cairo_stroke(cr);
                }
            }

            // The glyph: white on the dark disc, dark on a light accent.
            const bool   ON_LIGHT = isLight(accent.r, accent.g, accent.b);
            const double INK      = ON_LIGHT ? mix(1.0, 0.08, turn) : 1.0;
            const auto   G        = glyphAt(turn, toward);
            const auto   AT       = [&](Point p) { return Point{C + p.x * D * GLYPH_SCALE, C + p.y * D * GLYPH_SCALE}; };

            cairo_set_line_width(cr, D * STROKE);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
            cairo_set_source_rgba(cr, INK, INK, INK, GLYPH_ALPHA);

            const auto L = AT(G.left), J = AT(G.joint), R = AT(G.right), T = AT(G.tail);
            cairo_move_to(cr, L.x, L.y);
            cairo_line_to(cr, J.x, J.y);
            cairo_line_to(cr, R.x, R.y);
            if (std::hypot(T.x - J.x, T.y - J.y) > 0.5) {
                cairo_move_to(cr, J.x, J.y);
                cairo_line_to(cr, T.x, T.y);
            }
            cairo_stroke(cr);

            cairo_surface_flush(surface);
            auto texture = g_pHyprRenderer->createTexture(surface);
            cairo_destroy(cr);
            cairo_surface_destroy(surface);
            return texture;
        }

        void draw(Render::CRenderContext& ctx, const PHLMONITOR& monitor) {
            auto&        s       = state();
            const double OPACITY = (s.alpha ? s.alpha->value() : 0.F) * hintOpacity(s.progress);
            if (OPACITY <= 0.01)
                return;

            const double SCALE  = monitor->m_scale;
            const int    DISC   = int(std::round(DIAMETER * SCALE));
            const int    SIZE   = int(std::ceil(DISC * POP_PEAK));
            const int    RING_Q = int(std::round(ringFill(s.progress) * STEPS));
            const int    TURN_Q = int(std::round((s.turn ? s.turn->value() : 0.F) * STEPS));
            const auto   ACCENT = accentColour();

            if (!s.texture || RING_Q != s.textureRing || TURN_Q != s.textureTurn || SIZE != s.textureSize || s.toward != s.textureEdge || ACCENT != s.textureAccent) {
                s.texture       = paint(SIZE, double(RING_Q) / STEPS, double(TURN_Q) / STEPS, s.toward, ACCENT);
                s.textureRing   = RING_Q;
                s.textureTurn   = TURN_Q;
                s.textureSize   = SIZE;
                s.textureEdge   = s.toward;
                s.textureAccent = ACCENT;
            }
            if (!s.texture)
                return;

            // In the middle of the gap the workspace has left, but never
            // closer to the edge than its own size allows.
            const double W      = monitor->m_transformedSize.x;
            const double H      = monitor->m_transformedSize.y;
            const bool   ACROSS = s.toward == Edge::Left || s.toward == Edge::Right;
            const double GAP_PX = s.gap * (ACROSS ? W : H);
            const double FROM   = std::max(GAP_PX / 2, DISC / 2.0 + MARGIN * SCALE);

            double cx = W / 2, cy = H / 2;
            switch (s.toward) {
                case Edge::Top: cy = FROM; break;
                case Edge::Bottom: cy = H - FROM; break;
                case Edge::Left: cx = FROM; break;
                case Edge::Right: cx = W - FROM; break;
            }

            // The texture has room for the pop; at rest it is drawn so the
            // disc is DISC px, during the pop up to POP_PEAK times that.
            const double SHOWN = SIZE / POP_PEAK * popScale(s.pop ? s.pop->value() : 1.F);

            CTexPassElement::SRenderData data;
            data.tex = s.texture;
            data.box = {cx - SHOWN / 2, cy - SHOWN / 2, SHOWN, SHOWN};
            data.a   = float(OPACITY);
            ctx.m_pass.add(makeUnique<CTexPassElement>(std::move(data)));
        }

        void makeVar(PHLANIMVAR<float>& var, float initial, const AnimConfig& config) {
            Animation::mgr()->createAnimation(initial, var, config, AVARDAMAGE_NONE);
            var->setUpdateCallback([](auto) { damage(); });
        }

    }

    void hint::init() {
        auto& s = state();
        defineCurves();

        s.fade    = curve(EASE, FADE_SPEED);
        s.turning = curve(EASE, TURN_SPEED);
        s.popping = curve(LINEAR, POP_SPEED);

        makeVar(s.alpha, 0.F, s.fade);
        makeVar(s.turn, 0.F, s.turning);
        makeVar(s.pop, 1.F, s.popping);

        s.reloaded = Event::bus()->m_events.config.reloaded.listen([] { defineCurves(); });

        // On top of windows, like the glow.
        s.render = Event::bus()->m_events.render.stage.listen([](const Event::SRenderStageEvent& e) {
            if (e.stage != RENDER_POST_WINDOWS || !e.context || !e.monitor || e.monitor != state().monitor.lock() || overview::drawingTile())
                return;
            draw(e.context->get(), e.monitor);
        });
    }

    void hint::shutdown() {
        auto& s = state();
        damage();
        s.render.reset();
        s.reloaded.reset();
        for (auto* var : {&s.alpha, &s.turn, &s.pop}) {
            if (*var) {
                (*var)->resetAllCallbacks();
                var->reset();
            }
        }
        s.texture.reset();
        s.monitor.reset();
    }

    void hint::show(const PHLMONITOR& monitor, Edge toward, double gap, double progress) {
        auto& s = state();
        if (!s.alpha || !s.turn || !s.pop || !settings().crossHint || !monitor)
            return;

        // A new pull starts as an arrow, whatever the last one ended as.
        if (s.alpha->goal() == 0.F) {
            s.armed = false;
            s.turn->setValueAndWarp(0.F);
            s.pop->setValueAndWarp(1.F);
        }
        if (s.monitor.lock() != monitor)
            damage();
        s.monitor  = monitor;
        s.toward   = toward;
        s.gap      = std::max(gap, 0.0);
        s.progress = std::max(progress, 0.0);
        s.alpha->setValueAndWarp(1.F);

        const bool ARMED = armedAt(s.progress);
        if (ARMED != s.armed) {
            s.armed  = ARMED;
            *s.turn  = ARMED ? 1.F : 0.F;
            if (ARMED) {
                s.pop->setValueAndWarp(0.F);
                *s.pop = 1.F;
            }
        }
        damage();
    }

    void hint::release() {
        auto& s = state();
        if (!s.alpha || s.alpha->goal() == 0.F)
            return;
        *s.alpha = 0.F;
    }

}
