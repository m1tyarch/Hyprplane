#include "slide.hpp"
#include "settings.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/config/shared/animation/AnimationTree.hpp>
#include <hyprland/src/render/Renderer.hpp>

#include <algorithm>
#include <cmath>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    Vector2D sideOf(const PHLMONITOR& monitor, Axis axis, int step) {
        static auto PGAP = CConfigValue<Config::INTEGER>("general:gaps_workspaces");
        if (!monitor)
            return {};
        const double SPAN = (axis == Axis::Horizontal ? monitor->m_size.x : monitor->m_size.y) + *PGAP;
        const double SIGN = step < 0 ? -1.0 : 1.0;
        return axis == Axis::Horizontal ? Vector2D{SIGN * SPAN, 0.0} : Vector2D{0.0, SIGN * SPAN};
    }

    void settle(const PHLWORKSPACE& from, Vector2D fromOffset, const PHLWORKSPACE& to, Vector2D toOffset, Vector2D side, bool swipe) {
        if (to) {
            to->m_renderOffset->setValue(toOffset);
            to->m_alpha->setValueAndWarp(1.F);
            slideTo(to, Vector2D{}, swipe);
        }

        if (from && from != to) {
            from->m_renderOffset->setValue(fromOffset);
            from->m_alpha->setValueAndWarp(1.F);
            slideTo(from, Vector2D{} - side, swipe);
        }

        const auto MONITOR = to ? to->m_monitor.lock() : nullptr;
        if (MONITOR)
            g_pHyprRenderer->damageMonitor(MONITOR);
    }

    double rubberBand(double pull, double span) {
        // The curve iOS uses for scroll views: 1 - 1/(x*c/limit + 1).
        constexpr double RESISTANCE = 0.55;
        const double     LIMIT      = span * 0.25;
        if (LIMIT <= 0)
            return 0;
        const double GIVE = (1.0 - 1.0 / (std::abs(pull) * RESISTANCE / LIMIT + 1.0)) * LIMIT;
        return pull < 0 ? -GIVE : GIVE;
    }

    namespace {
        struct SSwipeCurve {
            SP<Hyprutils::Animation::SAnimationPropertyConfig> config;
            std::vector<PHLWORKSPACEREF>                       borrowed;
        };

        SSwipeCurve& swipeCurve() {
            static SSwipeCurve s;
            return s;
        }

        SP<Hyprutils::Animation::SAnimationPropertyConfig> hyprlandCurve() {
            return Config::animationTree()->getAnimationPropertyConfig("workspacesIn");
        }

        // Hyprland's workspace animation with only the curve swapped, so
        // speed and whether animations are on still come from the config.
        SP<Hyprutils::Animation::SAnimationPropertyConfig> swipeConfig() {
            const auto& NAME = settings().swipeCurve;
            if (NAME.empty())
                return nullptr;
            std::string spec;
            if (Animation::mgr()->springExists(NAME))
                spec = "spring:" + NAME;
            else if (Animation::mgr()->bezierExists(NAME))
                spec = NAME;
            else
                return nullptr;

            const auto BASE   = hyprlandCurve();
            const auto VALUES = BASE ? BASE->pValues.lock() : nullptr;
            if (!VALUES)
                return nullptr;

            auto& s = swipeCurve();
            if (!s.config)
                s.config = makeShared<Hyprutils::Animation::SAnimationPropertyConfig>();
            s.config->overridden       = true;
            s.config->internalBezier   = spec;
            s.config->internalStyle    = VALUES->internalStyle;
            s.config->internalSpeed    = VALUES->internalSpeed;
            s.config->internalEnabled  = VALUES->internalEnabled;
            s.config->pValues          = s.config;
            s.config->pParentAnimation = BASE;
            return s.config;
        }

        void giveBack(const PHLWORKSPACE& workspace) {
            workspace->m_renderOffset->setConfig(hyprlandCurve());
            std::erase_if(swipeCurve().borrowed, [&](const auto& ref) { return !ref || ref.lock() == workspace; });
        }
    }

    void slideTo(const PHLWORKSPACE& workspace, Vector2D offset, bool swipe) {
        if (!workspace)
            return;
        // Hyprland's own workspace change may already be animating toward
        // the same goal, and hyprutils ignores a goal it already has: start a
        // fresh slide from where the workspace is drawn now.
        // Keys and wheel keep riding Hyprland's animation as they always have.
        if (!swipe) {
            *workspace->m_renderOffset = offset;
            return;
        }
        const auto FROM   = workspace->m_renderOffset->value();
        const auto CONFIG = swipeConfig();
        if (CONFIG)
            workspace->m_renderOffset->setConfig(CONFIG);
        workspace->m_renderOffset->setValueAndWarp(FROM);
        *workspace->m_renderOffset = offset;
        if (!CONFIG)
            return;
        // Registered after the slide starts: hyprutils runs an end callback
        // at once if nothing is animating.
        workspace->m_renderOffset->setCallbackOnEnd([ref = PHLWORKSPACEREF{workspace}](auto) {
            if (const auto WORKSPACE = ref.lock())
                giveBack(WORKSPACE);
        });
        auto& borrowed = swipeCurve().borrowed;
        if (std::ranges::none_of(borrowed, [&](const auto& ref) { return ref.lock() == workspace; }))
            borrowed.emplace_back(workspace);
    }

    void shutdown() {
        auto& s = swipeCurve();
        for (const auto& ref : s.borrowed) {
            if (const auto WORKSPACE = ref.lock()) {
                WORKSPACE->m_renderOffset->setCallbackOnEnd(nullptr);
                WORKSPACE->m_renderOffset->setConfig(hyprlandCurve());
            }
        }
        s.borrowed.clear();
        s.config.reset();
    }

}
