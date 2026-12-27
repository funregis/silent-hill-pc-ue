// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/input/health_light.h"

#include <algorithm>

namespace sh::input {
namespace {

// The green light is much the stronger for the eye: yellow and orange take less of it than on a screen.
struct Stop {
    int percent;
    LightColour colour;
};
constexpr Stop kStops[] = {{10, {255, 0, 0}}, {35, {255, 60, 0}}, {65, {255, 180, 0}}, {100, {0, 255, 0}}};

}  // namespace

LightColour health_light(int percent) {
    const Stop* below = &kStops[0];
    if (percent <= below->percent) return below->colour;
    for (const Stop& stop : kStops) {
        if (percent > stop.percent) {
            below = &stop;
            continue;
        }
        const int span = stop.percent - below->percent, at = percent - below->percent;
        const auto between = [&](std::uint8_t a, std::uint8_t b) {
            return static_cast<std::uint8_t>(a + (b - a) * at / std::max(span, 1));
        };
        return {between(below->colour.red, stop.colour.red), between(below->colour.green, stop.colour.green),
                between(below->colour.blue, stop.colour.blue)};
    }
    return below->colour;
}

}  // namespace sh::input
