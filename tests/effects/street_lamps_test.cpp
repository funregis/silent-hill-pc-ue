// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// gamedata/effects/street_lamps.json (engine/effects/street_lamps.h).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "engine/effects/street_lamps.h"
#include "framework/sh_test.h"

namespace fx = sh::effects;

SH_TEST(street_lamps_base_file) {
    std::ifstream in(std::string(SH_PROJECT_ROOT) + "/gamedata/effects/street_lamps.json", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto r = fx::parse_street_lamps(text);
    if (!r) std::fprintf(stderr, "street_lamps.json: %s\n", r.error().c_str());
    SH_CHECK(static_cast<bool>(r));
    if (!r) return;
    std::size_t places = 0;
    for (const fx::StreetLamps& l : r.value().lamps) {
        SH_CHECK(!l.maps.empty() && !l.places.empty());
        places += l.places.size();
        for (const fx::StreetLampPlace& p : l.places) {
            const auto& d = p.direction;
            SH_CHECK(std::abs(d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - 1.0f) < 1e-3f && d[1] > 0.9f);
        }
    }
    SH_CHECK(places == 506);
    SH_CHECK(r.value().night.view > 20.0f && r.value().night.fog >= 1.0f);
}

SH_TEST(street_lamps_parse) {
    // The cone leans the way the arm points: heading 90 is +x.
    const auto r = fx::parse_street_lamps(
        R"({"lamps": [{"name": "A", "maps": ["m"], "cone": [20, 50], "tilt": 30, "places": [[1, -5, 2, 90], [3, -5, 4]]}]})");
    SH_CHECK(static_cast<bool>(r) && r.value().lamps.size() == 1 && r.value().lamps[0].spot &&
             r.value().lamps[0].places.size() == 2);
    if (!r) return;
    const auto& d = r.value().lamps[0].places[0].direction;
    SH_CHECK(std::abs(d[0] - 0.5f) < 1e-3f && std::abs(d[1] - 0.866f) < 1e-3f && std::abs(d[2]) < 1e-3f);
    SH_CHECK(r.value().lamps[0].places[1].direction[1] == 1.0f);
    // Without a cone it shines all around.
    const auto all = fx::parse_street_lamps(R"({"lamps": [{"name": "A", "maps": ["m"], "places": []}]})");
    SH_CHECK(static_cast<bool>(all) && !all.value().lamps[0].spot);
    SH_CHECK(!fx::parse_street_lamps(R"({"lamps": [{"name": "A", "maps": ["m"], "places": [[1, 2]]}]})"));
    SH_CHECK(!fx::parse_street_lamps(R"({"lamps": [{"name": "A", "maps": ["m"], "cone": [50, 20], "places": []}]})"));
    SH_CHECK(!fx::parse_street_lamps(R"({"lamps": [{"name": "A", "maps": ["m"], "clears_fog": 2, "places": []}]})"));
    // Without "night" the map's own fog hides them.
    SH_CHECK(all.value().night.view == 0.0f && all.value().night.fog == 1.0f);
    SH_CHECK(!fx::parse_street_lamps(R"({"night": {"view": -1}, "lamps": []})"));
    SH_CHECK(!fx::parse_street_lamps(
        R"({"lamps": [{"name": "A", "maps": [], "places": []}, {"name": "A", "maps": [], "places": []}]})"));
}
