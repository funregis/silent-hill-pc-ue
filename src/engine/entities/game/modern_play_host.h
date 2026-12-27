// SPDX-License-Identifier: GPL-3.0-or-later
//
// The modern play options over the running game (engine/player/modern_play.h): the dodge in Harry's tick, the held
// clock and the shaken picture of a blow, and what monsters make of him when he goes dark and silent. Every answer
// is the original's when its option is off.
#pragma once

#include <array>
#include <cstdint>

#include "engine/player/modern_play.h"

namespace sh::play {

const ModernPlayData& data();

// A dodge is asked for: back by its key, to a side by its shoulder button pressed twice.
enum class DodgeWay { Back, Left, Right };
void request_dodge(DodgeWay way);
// Once before Harry's tick: starts his hop and gives it its way.
void before_player_tick();
// Nothing strikes him now.
bool dodging();

// A blow of Harry's landed, or he took one.
void blow_landed(Blow blow);
int push_percent(Blow blow);

// Once a frame with its step (Q12 seconds) and its updates: the percent of the clock the game runs at.
int step_clock(std::int32_t delta, int updates);
std::array<int, 2> picture_shake();
// The weapon wheel holds the clock while it is open.
void slow_for_wheel(bool open);
// How long the controller's button is held before the wheel opens, in milliseconds.
std::uint32_t wheel_pad_hold_ms();

// The share of their distance monsters see and hear Harry from.
int sight_percent();
int noise_percent();
// How long a monster that lost Harry keeps hunting him (smart_enemies), in ticks of the 60 Hz frame counter.
std::int32_t pursuit_frames();
// How many times their own reach Harry's guns have (gun_reach).
int gun_reach_times();
// The Q12 size Harry's body is posed at (harry_size). A staged cutscene keeps the original's: its shots are framed on
// it and the others' hands meet his. Everything else, a door or a telephone included, keeps the player's.
std::int32_t harry_body_scale();

}  // namespace sh::play
