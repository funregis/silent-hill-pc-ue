// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// The street lamps of the town (docs/RENDER.md 7.18): gamedata/effects/street_lamps.json names, per model of lamp, the
// maps it stands in, its light and every place where the map draws one. The original draws the posts and gives them no
// light; the setting street_lamps lights them. Rendering only: the simulation never reads them.
#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "formats/common/status.h"

namespace sh::effects {

struct StreetLampPlace {
    std::array<float, 3> position{0, 0, 0};   // metres, PS1 axes (y down): the bulb
    std::array<float, 3> direction{0, 1, 0};  // unit: the axis of its cone
};

// Every lamp of one model: the same light at each place.
struct StreetLamps {
    std::string name;
    std::vector<std::string> maps;
    std::array<float, 3> color{1, 1, 1};  // linear
    float intensity = 1.0f;
    float range = 10.0f;      // metres
    float radius = 0.1f;      // metres: the bulb's size (shadow softness)
    float near_clip = 0.0f;   // metres: shadow rays stop this short of it (the lantern around the bulb)
    bool spot = false;        // a cone; false: a lantern that shines all around
    float cone_inner = 30.0f;  // degrees from the axis
    float cone_outer = 50.0f;
    float clears_fog = 0.0f;  // 0..1: how much thinner the fog is on what stands in the light
    float glow = 0.0f;        // metres: the lamp's own faces nearer than this to the bulb shine
    std::vector<StreetLampPlace> places;
};

// How the lamps are seen where it is dark ("night"): the same whether or not the flashlight is on.
struct StreetLampNight {
    float view = 0.0f;  // metres: what stands in their light fades out towards this distance; 0: the map's own fog
    float fog = 1.0f;   // the reach of the night's fog, in shares of the map's
};

struct StreetLampSet {
    std::vector<StreetLamps> lamps;
    StreetLampNight night;
};

Result<StreetLampSet> parse_street_lamps(std::string_view json_text);
// gamedata/effects/street_lamps.json with the mods' patches; an empty set when no file exists.
Result<StreetLampSet> load_street_lamps(const std::filesystem::path& gamedata_dir, const std::filesystem::path& mods_dir,
                                        std::string* source);

}  // namespace sh::effects
