// SPDX-License-Identifier: GPL-3.0-or-later
// Two players on one screen: the halves of the display, the second game's start on a command line, whose a pad is and
// how loud the second game's effects are (engine/coop/split_screen.h).
#include "engine/coop/split_screen.h"
#include "framework/sh_test.h"

using namespace sh::coop::split;

SH_TEST(split_screen_halves_cover_the_display) {
    const Area screen{100, -20, 1921, 1081};
    SH_CHECK((half_of(screen, Layout::SideBySide, 0) == Area{100, -20, 960, 1081}));
    SH_CHECK((half_of(screen, Layout::SideBySide, 1) == Area{1060, -20, 961, 1081}));
    SH_CHECK((half_of(screen, Layout::Stacked, 0) == Area{100, -20, 1921, 540}));
    SH_CHECK((half_of(screen, Layout::Stacked, 1) == Area{100, 520, 1921, 541}));
    SH_CHECK(layout_from_config(0) == Layout::SideBySide && layout_from_config(1) == Layout::Stacked);
    SH_CHECK(layout_from_config(7) == Layout::SideBySide);
}

SH_TEST(split_screen_partner_start_goes_through_a_command_line) {
    const PartnerStart start{49152, "AB-12", {-1920, 0, 1920, 1080}, 0xFFFFFFFFFFull};
    const std::string text = to_text(start);
    SH_CHECK(text.find(' ') == std::string::npos);
    const auto back = partner_start_from_text(text);
    SH_CHECK(back && back->port == start.port && back->code == start.code && back->screen == start.screen &&
             back->window == start.window);
    for (const char* bad : {"", "1,A,0,0,100,100", "1,A,0,0,100,100,0,9", "0,A,0,0,100,100,0", "70000,A,0,0,100,100,0",
                            "1,,0,0,100,100,0", "1,A,0,0,0,100,0", "1,A,x,0,100,100,0"}) {
        SH_CHECK(!partner_start_from_text(bad));
    }
}

SH_TEST(split_screen_a_single_pad_is_the_second_players) {
    SH_CHECK(pad_player(0, 1) == 1);
    SH_CHECK(pad_player(0, 2) == 0 && pad_player(1, 2) == 1);
    SH_CHECK(pad_player(0, 3) == 0 && pad_player(1, 3) == 1 && pad_player(2, 3) == 0);
}

SH_TEST(split_screen_second_game_is_quiet_beside_the_first) {
    SH_CHECK(second_game_effects(0.0, true) < 0.25f);
    SH_CHECK(second_game_effects(10.0, true) > second_game_effects(5.0, true));
    SH_CHECK(second_game_effects(50.0, true) == 1.0f && second_game_effects(0.0, false) == 1.0f);
}
