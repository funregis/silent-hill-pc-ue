// SPDX-License-Identifier: GPL-3.0-or-later
//
// Two players on this screen (docs/coop/split-screen.md): the session of coop_session.h between this game and a second
// one started beside it, each window on its half of the display. The rules are engine/coop/split_screen.h's; this is
// their host: the second game's start, the windows, the pads and the sound of both.
#pragma once

#include <string>

#include "engine/coop/split_screen.h"

namespace sh::features::coop {

// (Second game) Before the window, after config.cfg: takes what the first game passed with --split-partner, sets this
// run's settings for player 2 and keeps this process from writing into the files both games share. False when `text`
// is not such a start.
bool split_start_second(const std::string& text);

sh::coop::split::Role split_role();

}  // namespace sh::features::coop
