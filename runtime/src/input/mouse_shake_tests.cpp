// SPDX-License-Identifier: GPL-3.0-only
// MOUSE SHAKE: a pointer shaken back and forth spins; aiming and sweeping over star bits never do.
#include "galaxy/input/mouse_shake.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

namespace {
int failures = 0;
void expect(bool ok, const char* what, double value = 0.0) {
    if (!ok) {
        ++failures;
        std::printf("FAILED: %s (%g)\n", what, value);
    }
}

constexpr double kPi = 3.14159265358979323846;

struct Run {
    unsigned shakes = 0;          // times the game's shake went down
    double first = -1.0;          // seconds to the first
    double held = 0.0;            // seconds it was held, all told
};

// The pointer at `where(t)` (seconds) sampled `rate` times a second for `seconds`.
template <class Where>
Run run(Where where, double rate, double seconds, std::uint8_t sensitivity = 3, bool vertical = false) {
    galaxy::input::MouseShake shake;
    Run out;
    bool was = false;
    const std::uint64_t start_us = 5'000'000;
    for (unsigned i = 0; i <= static_cast<unsigned>(rate * seconds); ++i) {
        const double t = i / rate;
        const float at = static_cast<float>(where(t));
        const bool now = shake.update(vertical ? 0.1f : at, vertical ? at : -0.2f, sensitivity,
                                      start_us + static_cast<std::uint64_t>(t * 1e6));
        if (now && !was) {
            ++out.shakes;
            if (out.first < 0.0) out.first = t;
        }
        if (now) out.held += 1.0 / rate;
        was = now;
    }
    return out;
}

// Back and forth `hz` times a second, `reach` either side of the middle.
auto swing(double hz, double reach) {
    return [hz, reach](double t) { return reach * std::sin(2.0 * kPi * hz * t); };
}
}  // namespace

int main() {
    using galaxy::input::MouseShake;
    for (const double rate : {60.0, 144.0, 1000.0}) {
        // A shake: five times a second, a fifth of the picture's width each way.
        const Run shaken = run(swing(5.0, 0.2), rate, 2.0);
        expect(shaken.shakes >= 4u, "shaken for two seconds, it spins again and again", shaken.shakes);
        expect(shaken.shakes <= 2.0 / (MouseShake::kCooldownUs * 1e-6) + 1.0, "no more than one each cooldown", shaken.shakes);
        expect(shaken.first >= 0.0 && shaken.first < 0.45, "the first spin within half a second", shaken.first);
        expect(std::fabs(shaken.held / shaken.shakes - MouseShake::kHoldUs * 1e-6) < 2.0 / rate + 1e-3,
               "each held as long as a controller's shake", shaken.held / shaken.shakes);
        // Up and down too.
        expect(run(swing(5.0, 0.2), rate, 1.0, 3, true).shakes >= 1u, "shaken up and down, it spins");
        // Shaken harder still, faster.
        expect(run(swing(7.0, 0.3), rate, 1.0).shakes >= 1u, "a fast shake spins");

        // Aiming: across the picture, then small corrections around a star bit.
        const auto aim = [](double t) {
            if (t < 0.3) return -0.6 + 1.2 * t / 0.3;
            return 0.6 + 0.02 * std::sin(2.0 * kPi * 6.0 * t);
        };
        expect(run(aim, rate, 2.0).shakes == 0u, "aiming does not spin");
        // Sweeping over star bits: wide, but back and forth a couple of times a second at most.
        for (const double hz : {1.0, 1.5, 2.0, 2.5}) {
            expect(run(swing(hz, 0.7), rate, 3.0).shakes == 0u, "sweeping over star bits does not spin", hz);
        }
        // A wiggle too small for the sensitivity.
        expect(run(swing(6.0, 0.05), rate, 2.0).shakes == 0u, "a small wiggle does not spin at 3");
        expect(run(swing(6.0, 0.05), rate, 2.0, 5).shakes == 0u, "nor at 5");
        // Sensitivity: a stroke of 0.24 spins at 3 (0.22) and above, not at 1 (0.40) or 2 (0.30).
        expect(run(swing(5.0, 0.12), rate, 1.0, 1).shakes == 0u, "a light shake at 1 does not spin");
        expect(run(swing(5.0, 0.12), rate, 1.0, 2).shakes == 0u, "nor at 2");
        expect(run(swing(5.0, 0.12), rate, 1.0, 3).shakes >= 1u, "it spins at 3");
        expect(run(swing(5.0, 0.12), rate, 1.0, 5).shakes >= 1u, "and at 5");
        // Two quick strokes, then still: not a shake.
        const auto twice = [](double t) { return t < 0.1 ? 0.0 : t < 0.2 ? 0.3 * (t - 0.1) / 0.1 : t < 0.3 ? 0.3 - 0.3 * (t - 0.2) / 0.1 : 0.0; };
        expect(run(twice, rate, 1.0).shakes == 0u, "two strokes alone do not spin");
    }
    // Reset forgets the strokes and lets go of a held shake.
    {
        MouseShake shake;
        bool on = false;
        std::uint64_t t = 1'000'000;
        const float points[] = {0.0f, 0.3f, -0.3f, 0.3f, -0.3f};
        for (const float x : points) {
            on = shake.update(x, 0.0f, 3, t) || on;
            t += 80'000;
        }
        expect(on, "four quick strokes spin");
        shake.reset();
        expect(!shake.update(-0.3f, 0.0f, 3, t), "reset: let go");
        expect(!shake.update(0.3f, 0.0f, 3, t + 80'000), "and the strokes before it are forgotten");
    }
    if (failures == 0) std::printf("mouse shake: all passed\n");
    return failures == 0 ? 0 : 1;
}
