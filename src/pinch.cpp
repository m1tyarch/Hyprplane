#include "pinch.hpp"
#include "overview.hpp"

namespace hyprplane {

    void COverviewPinchGesture::begin(const STrackpadGestureBegin& e) {
        ITrackpadGesture::begin(e);
        m_active = e.pinch && overview::pinchBegin();
    }

    void COverviewPinchGesture::update(const STrackpadGestureUpdate& e) {
        if (m_active && e.pinch)
            overview::pinchUpdate(e.pinch->scale);
    }

    void COverviewPinchGesture::end(const STrackpadGestureEnd& e) {
        if (m_active)
            overview::pinchEnd(e.pinch && e.pinch->cancelled);
        m_active = false;
    }

    // In or out, the same gesture: the overview's state says which.
    bool COverviewPinchGesture::isDirectionSensitive() {
        return false;
    }

}
