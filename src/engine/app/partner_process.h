// SPDX-License-Identifier: GPL-3.0-or-later
//
// A second game started beside this one, for the second player of a split screen (features/coop/coop_split.h): the same
// executable with --split-partner. It ends by itself when its session does; nothing here stops it.
#pragma once

#include <string>

#include "formats/common/status.h"

namespace sh::app {

// The game data the second game reads when this one was started with --data-dir (UTF-8).
void set_partner_data_dir(const std::string& dir);

// Starts it with `start` as the value of --split-partner. Fails where a game cannot start another (a phone).
Result<void> start_partner_game(const std::string& start);

// Whether the game started last still runs.
bool partner_game_running();

}  // namespace sh::app
