// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/input/wheel_pointer.h"

#include <cmath>
#include <numbers>

namespace sh::input {

namespace {
constexpr double kMiddle = 0.35;
constexpr double kStickPush = 0.5;
}  // namespace

void WheelPointer::move(double dx, double dy) {
    x_ += dx;
    y_ += dy;
    // Kept on the ring, so a turn of the hand is a turn of the choice however far the mouse went.
    if (const double length = std::hypot(x_, y_); length > 1.0) {
        x_ /= length;
        y_ /= length;
    }
}

void WheelPointer::stick(double x, double y) {
    if (const double length = std::hypot(x, y); length >= kStickPush) {
        x_ = x / length;
        y_ = y / length;
    }
}

int WheelPointer::choice(std::size_t count) const {
    if (count == 0 || std::hypot(x_, y_) < kMiddle) return -1;
    const double turn = std::atan2(x_, -y_) / (2.0 * std::numbers::pi);
    const int n = static_cast<int>(count);
    return (static_cast<int>(std::lround(turn * n)) + n) % n;
}

}  // namespace sh::input
