#include "peek.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

namespace hyprplane {

    double peekShare(double pulled) {
        return std::clamp(pulled / PEEK_DISTANCE, 0.0, 1.0);
    }

    void CBarPeekGesture::send(const std::string& line) {
        if (m_fd < 0)
            return;
        // Never blocks: a bar not reading just misses the line.
        (void)!write(m_fd, line.c_str(), line.size());
    }

    void CBarPeekGesture::begin(const STrackpadGestureBegin& e) {
        ITrackpadGesture::begin(e);
        m_pulled = 0;
        m_sent   = -1;
        if (m_fd >= 0)
            close(m_fd);
        const char* RUNTIME = std::getenv("XDG_RUNTIME_DIR");
        const auto  PATH    = std::string(RUNTIME ? RUNTIME : "/tmp") + "/top-bar-vol.fifo";
        m_fd                = open(PATH.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    }

    void CBarPeekGesture::update(const STrackpadGestureUpdate& e) {
        if (!e.swipe)
            return;
        m_pulled         = std::max(0.0, m_pulled + e.swipe->delta.y);
        const double NOW = peekShare(m_pulled);
        if (std::abs(NOW - m_sent) < 0.005)
            return;
        m_sent = NOW;
        char line[32];
        std::snprintf(line, sizeof(line), "peek %.3f\n", NOW);
        send(line);
    }

    void CBarPeekGesture::end(const STrackpadGestureEnd&) {
        send("peek end\n");
        if (m_fd >= 0)
            close(m_fd);
        m_fd = -1;
    }

    bool CBarPeekGesture::isDirectionSensitive() {
        return true;
    }

}
