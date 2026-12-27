// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/input/health_light.h"

#include "framework/sh_test.h"

using sh::input::health_light;
using sh::input::LightColour;

SH_TEST(health_light_from_green_to_red) {
    SH_CHECK((health_light(100) == LightColour{0, 255, 0}) && health_light(140) == health_light(100));
    SH_CHECK((health_light(65) == LightColour{255, 180, 0}));  // yellow
    SH_CHECK((health_light(35) == LightColour{255, 60, 0}));   // orange
    SH_CHECK((health_light(10) == LightColour{255, 0, 0}));
    SH_CHECK(health_light(0) == health_light(10) && health_light(-5) == health_light(10));
    // Every loss of health moves it on, never back.
    for (int p = 11; p <= 100; ++p) {
        const LightColour a = health_light(p - 1), b = health_light(p);
        SH_CHECK(a.red >= b.red && a.green <= b.green && a != b && b.blue == 0);
    }
}
