#include "glow.hpp"
#include "settings.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/devices/IKeyboard.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/RectPassElement.hpp>

#include <algorithm>
#include <cmath>

namespace hyprplane {

    Edge edgeOf(Axis axis, int step) {
        if (axis == Axis::Horizontal)
            return step < 0 ? Edge::Left : Edge::Right;
        return step < 0 ? Edge::Top : Edge::Bottom;
    }

    namespace {

        // How the glow looks. Deliberately quiet: a hint, not an alarm.
        constexpr float PEAK_ALPHA = 0.30F; // at the very edge, full strength
        constexpr float DEPTH      = 0.09F; // of the monitor's shorter side
        constexpr int   STRIPS     = 48;    // steps of the gradient

        // How it moves: its own soft curves, independent of how snappy the
        // user's fades are. Speeds are in tenths of a second, as in Hyprland.
        constexpr const char* CURVE      = "hyprplaneGlow";
        constexpr float       RISE_SPEED = 2.5F; // 250 ms in
        constexpr float       FADE_SPEED = 3.0F; // 300 ms out

        // A wheel step has no key to hold: its pulse rests at full strength
        // this long before it fades.
        constexpr auto PULSE_HOLD = std::chrono::milliseconds(150);

        struct SState {
            PHLMONITORREF       monitor;
            Edge                edge = Edge::Left;
            PHLANIMVAR<float>   strength;

            SP<Hyprutils::Animation::SAnimationPropertyConfig> rise, fade;

            uint64_t            pulse     = 0; // which pulse a callback belongs to
            uint64_t            heldPulse = 0;
            SP<CEventLoopTimer> pulseTimer;

            uint32_t            keyInFlight = 0; // the key being handled right now
            uint32_t            heldKey     = 0; // the key keeping the glow lit

            CHyprSignalListener render, key, reloaded;
        };

        SState& state() {
            static SState s;
            return s;
        }

        SP<Hyprutils::Animation::SAnimationPropertyConfig> curve(float speed) {
            auto config             = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
            config->overridden      = true;
            config->internalBezier  = CURVE;
            config->internalSpeed   = speed;
            config->internalEnabled = 1;
            config->pValues         = config;
            return config;
        }

        void defineCurve() {
            // Ease in and out (a sine curve): no jolt at either end.
            Animation::mgr()->addBezierWithName(CURVE, {0.37, 0.0}, {0.63, 1.0});
        }

        // The glow takes the accent colour of the user's focused-window border,
        // so it belongs to the rest of their desktop.
        CHyprColor accent() {
            static auto PACTIVE   = CConfigValue<Config::IComplexConfigValue>("general:col.active_border");
            const auto* GRADIENT  = sc<Config::CGradientValueData*>(PACTIVE.ptr());
            CHyprColor  colour    = GRADIENT && !GRADIENT->m_colors.empty() ? GRADIENT->m_colors.front() : CHyprColor{1.0, 1.0, 1.0, 1.0};
            colour.a              = 1.0;
            return colour;
        }

        void rise() {
            auto& s = state();
            s.strength->setConfig(s.rise);
            *s.strength = 1.F;
        }

        void fadeOut() {
            auto& s = state();
            if (!s.strength)
                return;
            s.heldKey = 0;
            s.strength->setConfig(s.fade);
            *s.strength = 0.F;
        }

        void damage() {
            if (const auto MONITOR = state().monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
        }

        // Points the glow at a monitor and edge, clearing the old spot if it moves.
        void aim(const PHLMONITOR& monitor, Edge edge) {
            auto& s = state();
            if (s.monitor.lock() != monitor || s.edge != edge)
                damage();
            s.monitor = monitor;
            s.edge    = edge;
        }

        void draw(Render::CRenderContext& ctx, const PHLMONITOR& monitor) {
            const auto& s     = state();
            const float LEVEL = s.strength ? s.strength->value() : 0.F;
            if (LEVEL <= 0.002F)
                return;

            const double W     = monitor->m_transformedSize.x;
            const double H     = monitor->m_transformedSize.y;
            const double DEPTH_PX = std::round(std::min(W, H) * DEPTH);
            const double STEP  = DEPTH_PX / STRIPS;
            const auto   COLOUR = accent();

            for (int i = 0; i < STRIPS; i++) {
                // Quadratic falloff from the edge inward.
                const double T     = (i + 0.5) / STRIPS;
                const float  ALPHA = PEAK_ALPHA * LEVEL * float((1.0 - T) * (1.0 - T));
                const double AT    = std::round(i * STEP);
                const double SIZE  = std::round((i + 1) * STEP) - AT;

                CBox box;
                switch (s.edge) {
                    case Edge::Left: box = {AT, 0, SIZE, H}; break;
                    case Edge::Right: box = {W - AT - SIZE, 0, SIZE, H}; break;
                    case Edge::Top: box = {0, AT, W, SIZE}; break;
                    case Edge::Bottom: box = {0, H - AT - SIZE, W, SIZE}; break;
                }

                CRectPassElement::SRectData rect;
                rect.box   = box;
                rect.color = COLOUR.modifyA(ALPHA);
                ctx.m_pass.add(makeUnique<CRectPassElement>(rect));
            }
        }

    }

    void glow::init() {
        auto& s = state();
        defineCurve();
        s.rise = curve(RISE_SPEED);
        s.fade = curve(FADE_SPEED);

        Animation::mgr()->createAnimation(0.F, s.strength, s.rise, AVARDAMAGE_NONE);
        s.strength->setUpdateCallback([](auto) { damage(); });

        s.pulseTimer = makeShared<CEventLoopTimer>(
            std::nullopt,
            [](SP<CEventLoopTimer>, void*) {
                if (state().heldPulse == state().pulse)
                    fadeOut();
            },
            nullptr);
        g_pEventLoopManager->addTimer(s.pulseTimer);

        // Hyprland reports a key before running its binds, so a move made by a
        // bind can tell which key caused it, and keep the glow while it is held.
        s.key = Event::bus()->m_events.input.keyboard.key.listen([](const IKeyboard::SKeyEvent& e, Event::SCallbackInfo&) {
            auto& s = state();
            if (e.state == WL_KEYBOARD_KEY_STATE_PRESSED) {
                s.keyInFlight = e.keycode;
                g_pEventLoopManager->doLater([KEY = e.keycode] {
                    if (state().keyInFlight == KEY)
                        state().keyInFlight = 0;
                });
            } else if (s.heldKey && e.keycode == s.heldKey)
                fadeOut();
        });

        // Make sure the curve exists whatever a config reload does to curves.
        s.reloaded = Event::bus()->m_events.config.reloaded.listen([] { defineCurve(); });

        // After windows, before the bar and notifications on top of them.
        s.render = Event::bus()->m_events.render.stage.listen([](const Event::SRenderStageEvent& e) {
            if (e.stage != RENDER_POST_WINDOWS || !e.context || !e.monitor || e.monitor != state().monitor.lock())
                return;
            draw(e.context->get(), e.monitor);
        });
    }

    void glow::shutdown() {
        auto& s = state();
        damage();
        s.render.reset();
        s.key.reset();
        s.reloaded.reset();
        if (s.pulseTimer) {
            g_pEventLoopManager->removeTimer(s.pulseTimer);
            s.pulseTimer.reset();
        }
        if (s.strength) {
            s.strength->resetAllCallbacks();
            s.strength.reset();
        }
        s.monitor.reset();
    }

    void glow::hold(const PHLMONITOR& monitor, Edge edge, float strength) {
        auto& s = state();
        if (!s.strength || !settings().deadEndGlow)
            return;
        aim(monitor, edge);
        s.pulse++; // a running pulse must not fade a held glow
        s.heldKey = 0;
        s.strength->setValueAndWarp(std::clamp(strength, 0.F, 1.F));
        damage();
    }

    void glow::release() {
        auto& s = state();
        if (!s.strength || s.strength->goal() == 0.F)
            return;
        s.pulse++;
        fadeOut();
    }

    void glow::press(const PHLMONITOR& monitor, Edge edge) {
        auto& s = state();
        if (!s.strength || !settings().deadEndGlow)
            return;
        aim(monitor, edge);
        const auto PULSE = ++s.pulse;

        // From a key: lit for as long as the key is down.
        if (s.keyInFlight) {
            s.heldKey = s.keyInFlight;
            rise();
            return;
        }

        // From the wheel: rise, rest a moment, fade.
        s.heldKey = 0;
        rise();
        s.strength->setCallbackOnEnd([PULSE](auto) {
            auto& s = state();
            if (s.pulse != PULSE || !s.pulseTimer)
                return;
            s.heldPulse = PULSE;
            s.pulseTimer->updateTimeout(PULSE_HOLD);
        });
    }

}
