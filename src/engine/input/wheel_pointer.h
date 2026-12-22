// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

namespace sh::input {

// What a ring of choices (the weapon wheel) is pointed at with: a point the mouse carries round and the stick places,
// in units of the ring's radius.
class WheelPointer {
public:
    void reset() { x_ = y_ = 0.0; }
    void move(double dx, double dy);
    // A stick pushed past its middle takes over; a released one leaves the last choice.
    void stick(double x, double y);
    // The entry pointed at of `count` standing clockwise from the top, -1 while the point is near the middle.
    int choice(std::size_t count) const;

private:
    double x_ = 0.0, y_ = 0.0;
};

}  // namespace sh::input
