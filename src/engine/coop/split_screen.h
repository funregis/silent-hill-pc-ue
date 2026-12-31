// SPDX-License-Identifier: GPL-3.0-or-later
//
// Two players on one screen (docs/coop/split-screen.md): the second player's game is a process of its own, joined to
// the first one's room on this machine, and each window covers one half of the display. The rules both games follow:
// which half is whose, what the first game tells the second on its command line, whose a pad is, and how loud the
// second game's own sounds are over the first one's.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sh::coop::split {

enum class Role : std::uint8_t {
    None,    // no split screen
    First,   // this game opened it: player 1, the room's host
    Second,  // started by the first game: player 2
};

// The config's `split_screen` key.
enum class Layout : std::uint8_t {
    SideBySide = 0,  // player 1 left, player 2 right
    Stacked = 1,     // player 1 above, player 2 below
};
Layout layout_from_config(int value);

struct Area {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Area&) const = default;
};
// Player 0's or 1's half of `screen`; the two halves cover it whole, an odd pixel going to the second.
Area half_of(const Area& screen, Layout layout, int player);

// What the second game needs to join the first (--split-partner): the port of its room on this machine, the room's
// code, the display both share, and the first game's window as the system names it (0: unknown).
struct PartnerStart {
    std::uint16_t port = 0;
    std::string code;
    Area screen;
    std::uint64_t window = 0;
};
std::string to_text(const PartnerStart& start);
std::optional<PartnerStart> partner_start_from_text(std::string_view text);

// Whose the pad `index` of `count` is, both games having them in one order: a single pad is player 2's (player 1 has
// the keyboard and the mouse), of several the second is, and any other is player 1's.
int pad_player(int index, int count);

// The level of the second game's effects: both games play what happens around their own player into the same
// speakers, so where the players stand together nearly everything would sound twice.
float second_game_effects(double distance_m, bool same_map);

}  // namespace sh::coop::split
