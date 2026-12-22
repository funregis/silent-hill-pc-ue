// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/input/wheel_pointer.h"

#include "framework/sh_test.h"

using sh::input::WheelPointer;

SH_TEST(wheel_pointer_goes_clockwise_from_the_top) {
    WheelPointer p;
    SH_CHECK(p.choice(4) == -1);
    p.move(0.0, -1.0);
    SH_CHECK(p.choice(4) == 0 && p.choice(1) == 0 && p.choice(0) == -1);
    p.reset();
    p.move(1.0, 0.0);
    SH_CHECK(p.choice(4) == 1);
    p.reset();
    p.move(0.0, 1.0);
    SH_CHECK(p.choice(4) == 2);
    p.reset();
    p.move(-1.0, -0.1);
    SH_CHECK(p.choice(4) == 3);
    p.reset();
    p.move(-0.3, -1.0);  // just left of the top still is the top
    SH_CHECK(p.choice(4) == 0);
}

SH_TEST(wheel_pointer_stays_on_the_ring) {
    WheelPointer p;
    p.move(500.0, 0.0);
    p.move(-2.0, 0.0);  // no long way back after a long way out
    SH_CHECK(p.choice(4) == 3);
    p.reset();
    p.move(0.1, 0.1);
    SH_CHECK(p.choice(4) == -1);
}

SH_TEST(wheel_pointer_stick_keeps_its_last_choice) {
    WheelPointer p;
    p.stick(0.0, 0.9);
    SH_CHECK(p.choice(4) == 2);
    p.stick(0.05, -0.1);
    SH_CHECK(p.choice(4) == 2);
}
