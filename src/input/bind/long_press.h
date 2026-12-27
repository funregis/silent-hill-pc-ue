// SPDX-License-Identifier: GPL-3.0-or-later
//
// A button that acts only once it has been held for a while, so a click by accident (a stick pushed in while running)
// does nothing.

#pragma once

#include <cstdint>

namespace sh::input {

class LongPress {
public:
    // One frame of the button; true from the moment it has been down for `wait_ms` until it is let go.
    bool step(std::uint32_t now_ms, bool down, std::uint32_t wait_ms) {
        if (down && !down_) since_ms_ = now_ms;
        down_ = down;
        return down && now_ms - since_ms_ >= wait_ms;
    }

private:
    bool down_ = false;
    std::uint32_t since_ms_ = 0;
};

}  // namespace sh::input
