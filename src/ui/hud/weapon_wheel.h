// SPDX-License-Identifier: GPL-3.0-or-later
//
// The weapon wheel (config.cfg weapon_wheel): while its key is held, the owned weapons and healing items stand in a
// ring over the running game, the mouse or the right stick points at one, and letting go takes it.
#pragma once

namespace sh::ui {

// Once a frame with the state of the bind and the notches of the mouse wheel.
void weapon_wheel_update(bool held, int notches);
bool weapon_wheel_open();

}  // namespace sh::ui
