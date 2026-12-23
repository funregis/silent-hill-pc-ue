// SPDX-License-Identifier: GPL-3.0-or-later
//
// A button pressed twice quickly, told from one pressed once: the button's own action waits for the second press
// that may come, so a double press never sets it off.

#pragma once

#include <cstdint>

namespace sh::input {

// The second press comes at most this long after the first.
inline constexpr std::uint32_t kDoubleTapMs = 280;

class DoubleTap {
public:
    // One frame of the button.
    void step(std::uint32_t now_ms, bool down) {
        twice_ = once_ = tap_ = false;
        const bool pressed = down && !down_;
        down_ = down;
        if (waiting_ && now_ms - since_ms_ > kDoubleTapMs) {
            waiting_ = false;
            once_ = true;
            tap_ = !down || pressed;
        }
        if (!pressed) return;
        if (waiting_) {
            waiting_ = false;
            twice_ = true;
        } else {
            waiting_ = true;
            since_ms_ = now_ms;
        }
    }
    // The press under way belongs to something else.
    void hold_off() {
        const bool down = down_;
        *this = DoubleTap{};
        down_ = down;
    }

    // The second press came this frame.
    bool twice() const { return twice_; }
    // The wait for a second press ended without one; tapped() too when the button is up again by then.
    bool once() const { return once_; }
    bool tapped() const { return tap_; }

private:
    bool down_ = false, waiting_ = false;
    bool twice_ = false, once_ = false, tap_ = false;
    std::uint32_t since_ms_ = 0;
};

}  // namespace sh::input
