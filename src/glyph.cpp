#include "glyph.hpp"

#include <algorithm>
#include <cmath>

namespace hyprplane {

    namespace {

        // An arrow pointing up: tip, wings leaning back, shaft to the tail.
        constexpr Point ARROW_TIP{0.0, -0.30};
        constexpr Point ARROW_LEFT{-0.24, -0.06};
        constexpr Point ARROW_RIGHT{0.24, -0.06};
        constexpr Point ARROW_TAIL{0.0, 0.30};

        // A check mark: short stroke down to the joint, long stroke up right.
        // Optically centred, so a little left and low.
        constexpr Point CHECK_LEFT{-0.26, 0.02};
        constexpr Point CHECK_JOINT{-0.07, 0.21};
        constexpr Point CHECK_RIGHT{0.29, -0.19};

        // Turns a point of the upward arrow to point toward an edge.
        Point turned(Point p, Edge toward) {
            switch (toward) {
                case Edge::Top: return p;
                case Edge::Bottom: return {-p.x, -p.y};
                case Edge::Left: return {p.y, -p.x};
                case Edge::Right: return {-p.y, p.x};
            }
            return p;
        }

        Point lerp(Point a, Point b, double t) {
            return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        }

        double smoothstep(double from, double to, double x) {
            const double T = std::clamp((x - from) / (to - from), 0.0, 1.0);
            return T * T * (3.0 - 2.0 * T);
        }

    }

    Glyph glyphAt(double morph, Edge toward) {
        const double T = std::clamp(morph, 0.0, 1.0);

        // The head turns into the check rather than folding flat: each wing
        // is an arm from the joint that swings round to a check stroke, both
        // the same way by about the same angle, while the joint slides from
        // the tip to the check's vertex and the shaft retracts into it.
        const Point TIP   = turned(ARROW_TIP, toward);
        const Point WINGS[2] = {turned(ARROW_LEFT, toward), turned(ARROW_RIGHT, toward)};
        const Point TAIL  = turned(ARROW_TAIL, toward);

        struct SArm {
            double angle, length;
        };
        const auto ARM = [](Point from, Point to) { return SArm{std::atan2(to.y - from.y, to.x - from.x), std::hypot(to.x - from.x, to.y - from.y)}; };
        const auto WRAP = [](double a) {
            while (a <= -M_PI)
                a += 2 * M_PI;
            while (a > M_PI)
                a -= 2 * M_PI;
            return a;
        };

        const SArm CHECK_ARMS[2] = {ARM(CHECK_JOINT, CHECK_LEFT), ARM(CHECK_JOINT, CHECK_RIGHT)};

        // Which wing becomes which stroke: the pairing where both swing most alike.
        double bestScore = 1e9, turnA = 0, turnB = 0;
        int    first     = 0;
        for (int i = 0; i < 2; i++) {
            const SArm A  = ARM(TIP, WINGS[i]);
            const SArm B  = ARM(TIP, WINGS[1 - i]);
            const double DA = WRAP(CHECK_ARMS[0].angle - A.angle);
            const double DB = DA + WRAP(CHECK_ARMS[1].angle - B.angle - DA);
            const double SCORE = std::abs(DA - DB);
            if (SCORE < bestScore) {
                bestScore = SCORE;
                first     = i;
                turnA     = DA;
                turnB     = DB;
            }
        }

        const Point JOINT = lerp(TIP, CHECK_JOINT, T);
        const auto  SWING = [&](Point wing, SArm target, double turn) {
            const SArm   FROM  = ARM(TIP, wing);
            const double ANGLE = FROM.angle + turn * T;
            const double LEN   = FROM.length + (target.length - FROM.length) * T;
            return Point{JOINT.x + std::cos(ANGLE) * LEN, JOINT.y + std::sin(ANGLE) * LEN};
        };

        // The shaft is gone by two thirds of the way, so the turning head
        // reads on its own.
        const double SHAFT = 1.0 - smoothstep(0.0, 0.66, T);

        return Glyph{
            .left  = T >= 1.0 ? CHECK_LEFT : SWING(WINGS[first], CHECK_ARMS[0], turnA),
            .joint = JOINT,
            .right = T >= 1.0 ? CHECK_RIGHT : SWING(WINGS[1 - first], CHECK_ARMS[1], turnB),
            .tail  = {JOINT.x + (TAIL.x - TIP.x) * SHAFT, JOINT.y + (TAIL.y - TIP.y) * SHAFT},
        };
    }

    double ringFill(double progress) {
        return std::clamp(progress, 0.0, 1.0);
    }

    bool armedAt(double progress) {
        return progress >= 1.0;
    }

    double popScale(double t) {
        if (t <= 0.0 || t >= 1.0)
            return 1.0;
        return 1.0 + (POP_PEAK - 1.0) * std::sin(M_PI * t);
    }

    bool isLight(double r, double g, double b) {
        // Relative luminance, near enough for a yes or no.
        return 0.2126 * r + 0.7152 * g + 0.0722 * b > 0.6;
    }

    double hintOpacity(double progress) {
        return smoothstep(0.0, 0.25, progress);
    }

    double kickAt(double seconds) {
        if (seconds <= 0)
            return 0;
        const double U = seconds / KICK_PEAK;
        return U * std::exp(1 - U);
    }

}
