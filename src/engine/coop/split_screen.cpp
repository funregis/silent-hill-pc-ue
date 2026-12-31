// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/coop/split_screen.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace sh::coop::split {

namespace {

constexpr double kTogetherM = 4.0;      // up to here the first game is heard for both
constexpr double kApartM = 16.0;        // from here on the second game's effects have their full level
constexpr float kTogetherLevel = 0.2f;  // what is left of them: the second player's own menus and pickups

template <typename T>
bool number(std::string_view text, T& out) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc() && end == text.data() + text.size();
}

}  // namespace

Layout layout_from_config(int value) { return value == 1 ? Layout::Stacked : Layout::SideBySide; }

Area half_of(const Area& screen, Layout layout, int player) {
    Area a = screen;
    int Area::*const start = layout == Layout::Stacked ? &Area::y : &Area::x;
    int Area::*const size = layout == Layout::Stacked ? &Area::h : &Area::w;
    const int first = screen.*size / 2;
    a.*start = player == 0 ? screen.*start : screen.*start + first;
    a.*size = player == 0 ? first : screen.*size - first;
    return a;
}

std::string to_text(const PartnerStart& s) {
    std::string text = std::to_string(s.port) + "," + s.code;
    for (const int v : {s.screen.x, s.screen.y, s.screen.w, s.screen.h}) text += "," + std::to_string(v);
    return text + "," + std::to_string(s.window);
}

std::optional<PartnerStart> partner_start_from_text(std::string_view text) {
    std::array<std::string_view, 7> field;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const std::size_t comma = text.find(',');
        if ((comma == std::string_view::npos) != (i + 1 == field.size())) return std::nullopt;
        field[i] = text.substr(0, comma);
        if (comma != std::string_view::npos) text.remove_prefix(comma + 1);
    }
    PartnerStart s;
    s.code = field[1];
    if (!number(field[0], s.port) || s.port == 0 || s.code.empty() || !number(field[2], s.screen.x) ||
        !number(field[3], s.screen.y) || !number(field[4], s.screen.w) || !number(field[5], s.screen.h) ||
        !number(field[6], s.window) || s.screen.w < 2 || s.screen.h < 2) {
        return std::nullopt;
    }
    return s;
}

int pad_player(int index, int count) { return count == 1 || index == 1 ? 1 : 0; }

float second_game_effects(double distance_m, bool same_map) {
    if (!same_map) return 1.0f;
    const double apart = std::clamp((distance_m - kTogetherM) / (kApartM - kTogetherM), 0.0, 1.0);
    return kTogetherLevel + (1.0f - kTogetherLevel) * static_cast<float>(apart);
}

}  // namespace sh::coop::split
