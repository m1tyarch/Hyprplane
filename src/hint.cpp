#include "hint.hpp"
#include "glyph.hpp"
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

        // How it looks: a white glyph on a small dark disc, like a system HUD.
        constexpr double DIAMETER     = 56.0;  // logical px
        constexpr double MARGIN       = 12.0;  // logical px from the screen edge, at least
        constexpr double GLYPH_SCALE  = 0.62;  // of the diameter
        constexpr double STROKE       = 0.075; // of the diameter
        constexpr double DISC_ALPHA   = 0.38;
        constexpr double GLYPH_ALPHA  = 0.95;
        constexpr int    MORPH_STEPS  = 96; // textures differ at most this finely

        constexpr const char* CURVE      = "hyprplaneHint";
        constexpr float       FADE_SPEED = 1.5F; // 150 ms out

        struct SState {
            PHLMONITORREF     monitor;
            Edge              toward   = Edge::Top;
            double            gap      = 0;
            double            progress = 0;
            PHLANIMVAR<float> alpha; // 1 while held, fades to 0 on release

            SP<Hyprutils::Animation::SAnimationPropertyConfig> fade;

            // The last texture drawn, and what it was drawn for.
            SP<Render::ITexture> texture;
            int                  textureMorph = -1;
            Edge                 textureEdge  = Edge::Top;
            int                  textureSize  = 0;

            CHyprSignalListener render, reloaded;
        };

        SState& state() {
            static SState s;
            return s;
        }

        void defineCurve() {
            Animation::mgr()->addBezierWithName(CURVE, {0.25, 0.1}, {0.25, 1.0}); // ease out
        }

        void damage() {
            if (const auto MONITOR = state().monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
        }

        SP<Render::ITexture> paint(int size, double morph, Edge toward) {
            auto* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
            auto* cr      = cairo_create(surface);
            const double S = size;

            cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
            cairo_paint(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

            cairo_arc(cr, S / 2, S / 2, S / 2, 0, 2 * M_PI);
            cairo_set_source_rgba(cr, 0, 0, 0, DISC_ALPHA);
            cairo_fill(cr);

            const auto G  = glyphAt(morph, toward);
            const auto AT = [&](Point p) { return Point{S / 2 + p.x * S * GLYPH_SCALE, S / 2 + p.y * S * GLYPH_SCALE}; };

            cairo_set_line_width(cr, S * STROKE);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
            cairo_set_source_rgba(cr, 1, 1, 1, GLYPH_ALPHA);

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

            const double SCALE = monitor->m_scale;
            const int    SIZE  = int(std::round(DIAMETER * SCALE));
            const int    MORPH = int(std::round(hintMorph(s.progress) * MORPH_STEPS));
            if (!s.texture || MORPH != s.textureMorph || s.toward != s.textureEdge || SIZE != s.textureSize) {
                s.texture      = paint(SIZE, double(MORPH) / MORPH_STEPS, s.toward);
                s.textureMorph = MORPH;
                s.textureEdge  = s.toward;
                s.textureSize  = SIZE;
            }
            if (!s.texture)
                return;

            // In the middle of the gap the workspace has left, but never
            // closer to the edge than its own size allows.
            const double W      = monitor->m_transformedSize.x;
            const double H      = monitor->m_transformedSize.y;
            const bool   ACROSS = s.toward == Edge::Left || s.toward == Edge::Right;
            const double GAP_PX = s.gap * (ACROSS ? W : H);
            const double FROM   = std::max(GAP_PX / 2, SIZE / 2.0 + MARGIN * SCALE);

            double cx = W / 2, cy = H / 2;
            switch (s.toward) {
                case Edge::Top: cy = FROM; break;
                case Edge::Bottom: cy = H - FROM; break;
                case Edge::Left: cx = FROM; break;
                case Edge::Right: cx = W - FROM; break;
            }

            CTexPassElement::SRenderData data;
            data.tex = s.texture;
            data.box = {std::round(cx - SIZE / 2.0), std::round(cy - SIZE / 2.0), double(SIZE), double(SIZE)};
            data.a   = float(OPACITY);
            ctx.m_pass.add(makeUnique<CTexPassElement>(std::move(data)));
        }

    }

    void hint::init() {
        auto& s = state();
        defineCurve();

        s.fade                  = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
        s.fade->overridden      = true;
        s.fade->internalBezier  = CURVE;
        s.fade->internalSpeed   = FADE_SPEED;
        s.fade->internalEnabled = 1;
        s.fade->pValues         = s.fade;

        Animation::mgr()->createAnimation(0.F, s.alpha, s.fade, AVARDAMAGE_NONE);
        s.alpha->setUpdateCallback([](auto) { damage(); });

        s.reloaded = Event::bus()->m_events.config.reloaded.listen([] { defineCurve(); });

        // On top of windows, like the glow.
        s.render = Event::bus()->m_events.render.stage.listen([](const Event::SRenderStageEvent& e) {
            if (e.stage != RENDER_POST_WINDOWS || !e.context || !e.monitor || e.monitor != state().monitor.lock())
                return;
            draw(e.context->get(), e.monitor);
        });
    }

    void hint::shutdown() {
        auto& s = state();
        damage();
        s.render.reset();
        s.reloaded.reset();
        if (s.alpha) {
            s.alpha->resetAllCallbacks();
            s.alpha.reset();
        }
        s.texture.reset();
        s.monitor.reset();
    }

    void hint::show(const PHLMONITOR& monitor, Edge toward, double gap, double progress) {
        auto& s = state();
        if (!s.alpha || !settings().crossHint || !monitor)
            return;
        if (s.monitor.lock() != monitor)
            damage();
        s.monitor  = monitor;
        s.toward   = toward;
        s.gap      = std::max(gap, 0.0);
        s.progress = std::max(progress, 0.0);
        s.alpha->setValueAndWarp(1.F);
        damage();
    }

    void hint::release() {
        auto& s = state();
        if (!s.alpha || s.alpha->goal() == 0.F)
            return;
        *s.alpha = 0.F;
    }

}
