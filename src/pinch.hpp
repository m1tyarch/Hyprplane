#pragma once

// The overview's pinch: registered in Hyprland's trackpad gestures like the
// plane's swipes, it hands the fingers' spread to the overview.

#include <hyprland/src/managers/input/trackpad/gestures/ITrackpadGesture.hpp>

namespace hyprplane {

    class COverviewPinchGesture : public ITrackpadGesture {
      public:
        void begin(const STrackpadGestureBegin& e) override;
        void update(const STrackpadGestureUpdate& e) override;
        void end(const STrackpadGestureEnd& e) override;
        bool isDirectionSensitive() override;

      private:
        bool m_active = false;
    };

}
