#pragma once

// A 1:1 touchpad swipe across the plane. One instance drives one axis: the
// current workspace and its grid neighbour follow the fingers, and on release
// the swipe either commits to the neighbour or springs back.
//
// Modelled on Hyprland's own CUnifiedWorkspaceSwipeGesture, which decides the
// axis globally from the animation style and the neighbour by ID ± 1. Here the
// axis belongs to the gesture and the neighbour comes from the grid model.

#include "grid.hpp"

#include <hyprland/src/managers/input/trackpad/gestures/ITrackpadGesture.hpp>
#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprutils/math/Vector2D.hpp>

#include <optional>
#include <vector>

namespace hyprplane {

    class CPlaneSwipeGesture : public ITrackpadGesture {
      public:
        explicit CPlaneSwipeGesture(Axis axis);
        ~CPlaneSwipeGesture() override;

        void begin(const STrackpadGestureBegin& e) override;
        void update(const STrackpadGestureUpdate& e) override;
        void end(const STrackpadGestureEnd& e) override;
        bool isDirectionSensitive() override;

      private:
        // A workspace whose rendering this swipe has taken over, with the flag
        // to hand back when the swipe lets go of it.
        struct SParticipant {
            PHLWORKSPACEREF workspace;
            bool            wasForced = false;
        };

        bool                      originStillValid() const;

        void                      take(const PHLWORKSPACE& workspace);
        void                      letGo(const PHLWORKSPACE& workspace, bool resetOffset);
        void                      letGoAll();
        void                      cancel();
        void                      reset();

        Axis                           m_axis;

        bool                           m_active = false;
        PHLWORKSPACE                   m_origin;
        PHLMONITORREF                  m_monitor;
        std::optional<WorkspaceNumber> m_previousId;
        std::optional<WorkspaceNumber> m_nextId;
        // At the edge of the plane, the monitor beyond it, if any: a swipe
        // that would commit there moves focus to that monitor instead.
        PHLMONITORREF                  m_previousMonitor;
        PHLMONITORREF                  m_nextMonitor;

        double                         m_delta            = 0;
        int                            m_initialDirection = 0;
        float                          m_averageSpeed     = 0;
        int                            m_speedSamples     = 0;
        bool                           m_glowing          = false;

        std::vector<SParticipant>      m_participants;
    };

}
