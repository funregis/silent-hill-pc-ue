// SPDX-License-Identifier: GPL-3.0-or-later
//
// Harry's health as the colour of a controller's light bar (config.cfg pad_light): green while he is whole, through
// yellow and orange to red.
#pragma once

#include <cstdint>

namespace sh::input {

struct LightColour {
    std::uint8_t red = 0, green = 0, blue = 0;
    bool operator==(const LightColour&) const = default;
};

// The colour at `percent` of the full health, 0..100.
LightColour health_light(int percent);

// What a pad shows by itself (SDL's colour of the first player): for the menus and with the setting off.
inline constexpr LightColour kIdleLight{0, 0, 64};

}  // namespace sh::input
