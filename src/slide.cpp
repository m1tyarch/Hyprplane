#include "slide.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/render/Renderer.hpp>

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

    void settle(const PHLWORKSPACE& from, Vector2D fromOffset, const PHLWORKSPACE& to, Vector2D toOffset, Vector2D side) {
        if (to) {
            to->m_renderOffset->setValue(toOffset);
            *to->m_renderOffset = Vector2D{};
            to->m_alpha->setValueAndWarp(1.F);
        }

        if (from && from != to) {
            from->m_renderOffset->setValue(fromOffset);
            *from->m_renderOffset = Vector2D{} - side;
            from->m_alpha->setValueAndWarp(1.F);
        }

        const auto MONITOR = to ? to->m_monitor.lock() : nullptr;
        if (MONITOR)
            g_pHyprRenderer->damageMonitor(MONITOR);
    }

}
