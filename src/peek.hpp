#pragma once

// A peek at the status bar: fingers swiping down draw a bar that keeps out
// of sight (top-bar.py) down with them, 1:1, for as long as they stay on
// the touchpad; letting go sends it away again. The bar is told over its
// FIFO: "peek <0..1>" while pulling, "peek end" on letting go.

#include <hyprland/src/managers/input/trackpad/gestures/ITrackpadGesture.hpp>

#include <string>

namespace hyprplane {

    // How far the fingers travel (touchpad units) to bring the bar all the way.
    inline constexpr double PEEK_DISTANCE = 90;

    // The share of the bar shown after `pulled` units of finger travel down.
    double peekShare(double pulled);

    class CBarPeekGesture : public ITrackpadGesture {
      public:
        void begin(const STrackpadGestureBegin& e) override;
        void update(const STrackpadGestureUpdate& e) override;
        void end(const STrackpadGestureEnd& e) override;
        bool isDirectionSensitive() override;

      private:
        void   send(const std::string& line);
        double m_pulled = 0, m_sent = -1;
        int    m_fd     = -1;
    };

}
