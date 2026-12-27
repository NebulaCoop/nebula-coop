// SPDX-License-Identifier: GPL-3.0-only
// MOUSE SHAKE (the keyboard's CONTROLS page): the mouse pointer shaken back and forth is the Wii Remote's shake, a spin.
//
// A shake is kStrokes quick strokes that each turn back on the one before, along the picture's width or its height:
// each at least as long as the sensitivity's reach and over within kMostStrokeUs, all of them within kWindowUs. Aiming
// moves the pointer one way and settles, so it never turns back fast enough; sweeping it over star bits turns back
// slower than a stroke may take. Like a controller's motion shake (switch_controller.h SwitchMotion) a shake holds the
// game's shake for kHoldUs, and the next cannot start for kCooldownUs: a pointer kept shaking spins again and again.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>

namespace galaxy::input {

class MouseShake {
public:
    static constexpr unsigned kStrokes = 3u;
    static constexpr std::uint64_t kMostStrokeUs = 160'000;
    static constexpr std::uint64_t kWindowUs = 450'000;
    static constexpr std::uint64_t kHoldUs = 60'000;
    static constexpr std::uint64_t kCooldownUs = 280'000;
    // How far the pointer comes back from where it went before that counts as turning back (pointer units: 2 are the
    // picture's width, and its height): a hand's tremor at the turn is not a stroke of its own.
    static constexpr float kTurn = 0.03f;

    // The shortest stroke at SHAKE SENSITIVITY 1 (a strong shake) to 5 (light), in pointer units: 3, the default, is a
    // ninth of the picture's width.
    [[nodiscard]] static constexpr float reach(std::uint8_t sensitivity) noexcept {
        constexpr float kReach[] = {0.40f, 0.30f, 0.22f, 0.16f, 0.12f};
        return kReach[(sensitivity < 1u ? 1u : sensitivity > 5u ? 5u : sensitivity) - 1u];
    }

    // The pointer at (x, y) at `now_us` (pointer units), on the picture; true while the game's shake is held.
    bool update(float x, float y, std::uint8_t sensitivity, std::uint64_t now_us) noexcept {
        const float shortest = reach(sensitivity);
        const bool shook = axes_[0].update(x, shortest, now_us) || axes_[1].update(y, shortest, now_us);
        if (shook && now_us >= cooldown_until_us_) {
            hold_until_us_ = now_us + kHoldUs;
            cooldown_until_us_ = now_us + kCooldownUs;
        }
        return now_us < hold_until_us_;
    }

    // No pointer to follow (off the picture, the setting off, another device's pointer): what was shaken is forgotten,
    // and a held shake lets go.
    void reset() noexcept {
        axes_ = {};
        hold_until_us_ = 0u;
    }

private:
    struct Axis {
        bool started = false;
        int direction = 0;            // the way the stroke now goes: +1, -1, 0 none yet
        float turned_at = 0.0f;       // where the stroke now going began
        std::uint64_t turned_us = 0;  // and when
        float extreme = 0.0f;         // the farthest it has gone this stroke
        std::uint64_t extreme_us = 0;
        // When each of the last quick, long strokes in a row began, each turning back on the one before: `strokes` of
        // them, the oldest first.
        std::array<std::uint64_t, kStrokes> began{};
        unsigned strokes = 0;

        // True when this sample's turn back ends the last of kStrokes quick, long strokes within kWindowUs.
        bool update(float at, float shortest, std::uint64_t now_us) noexcept {
            if (!started) {
                started = true;
                turned_at = extreme = at;
                turned_us = extreme_us = now_us;
                return false;
            }
            if (direction == 0) {
                // The first stroke: under way once the pointer has gone kTurn from where it was.
                if (std::fabs(at - turned_at) >= kTurn) {
                    direction = at > turned_at ? 1 : -1;
                    extreme = at;
                    extreme_us = now_us;
                } else {
                    turned_us = now_us;
                }
                return false;
            }
            if ((at - extreme) * static_cast<float>(direction) > 0.0f) {
                extreme = at;
                extreme_us = now_us;
                return false;
            }
            if (std::fabs(at - extreme) < kTurn) return false;
            // It turned back: the stroke went from turned_at to extreme.
            const bool quick = extreme_us - turned_us <= kMostStrokeUs;
            const bool long_enough = std::fabs(extreme - turned_at) >= shortest;
            if (quick && long_enough) {
                if (strokes == kStrokes) {
                    for (unsigned i = 1; i < kStrokes; ++i) began[i - 1u] = began[i];
                    --strokes;
                }
                began[strokes++] = turned_us;
            } else {
                strokes = 0u;
            }
            const bool shake = strokes == kStrokes && extreme_us - began[0] <= kWindowUs;
            // The next stroke, back the other way, from this one's end.
            direction = -direction;
            turned_at = extreme;
            turned_us = extreme_us;
            extreme = at;
            extreme_us = now_us;
            return shake;
        }
    };
    std::array<Axis, 2> axes_{};
    std::uint64_t hold_until_us_ = 0;
    std::uint64_t cooldown_until_us_ = 0;
};

}  // namespace galaxy::input
