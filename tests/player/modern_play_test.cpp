// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/player/modern_play.h"

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "framework/sh_test.h"

using namespace sh::play;

SH_TEST(modern_play_shipped_numbers) {
    std::ifstream in(std::string(SH_PROJECT_ROOT) + "/gamedata/config/modern_play.json");
    std::stringstream text;
    text << in.rdbuf();
    const sh::Result<ModernPlayData> d = ModernPlayData::parse(text.str());
    SH_CHECK(d);
    if (!d) return;
    SH_CHECK(d.value().dodge_safe_s > 0.0 && d.value().dodge_safe_s <= d.value().dodge_s);
    SH_CHECK(d.value().sight_percent < 100 && d.value().noise_percent < 100);
    for (const BlowFeel& b : d.value().blows) SH_CHECK(b.hold_s > 0.0 && b.hold_s < 0.15 && b.slow_percent < 100);
    SH_CHECK(!ModernPlayData::parse("["));
    // A number out of its range is brought back into it.
    const sh::Result<ModernPlayData> wild = ModernPlayData::parse(R"({"weapon_wheel": {"slow_percent": 0}})");
    SH_CHECK(wild && wild.value().wheel_slow_percent == 1);
}

SH_TEST(modern_play_dodge_covers_its_way_at_any_rate) {
    const ModernPlayData data;
    for (const double rate : {30.0, 60.0, 144.0}) {
        Dodge d;
        SH_CHECK(d.start(1024, data) && !d.start(0, data));
        SH_CHECK(d.safe(data));
        double way = 0.0, first = 0.0;
        for (int i = 0; i < static_cast<int>(rate); ++i) {
            const double step = d.step(1.0 / rate, data);
            if (i == 0) first = step;
            way += step;
        }
        SH_CHECK(std::abs(way - data.dodge_distance_m) < 1e-6);
        SH_CHECK(first > data.dodge_distance_m / data.dodge_s / rate);  // fast at first
        SH_CHECK(!d.running() && !d.safe(data) && d.heading() == 1024);
        SH_CHECK(d.start(0, data));  // rested
    }
}

SH_TEST(modern_play_dodge_rests) {
    const ModernPlayData data;
    Dodge d;
    d.start(0, data);
    d.step(data.dodge_s, data);
    SH_CHECK(!d.running() && !d.start(0, data));
    d.step(data.dodge_rest_s, data);
    SH_CHECK(d.start(0, data));
}

SH_TEST(modern_play_dodge_heading) {
    SH_CHECK(dodge_heading(100, 3000, true, true, false) == 3000);
    SH_CHECK(dodge_heading(100, 3000, false, false, true) == 1124);
    SH_CHECK(dodge_heading(100, 3000, false, true, false) == 3172);
    SH_CHECK(dodge_heading(100, 3000, false, false, false) == 2148);
}

SH_TEST(modern_play_blows_hold_and_shake) {
    HitFeel f;
    SH_CHECK(f.clock_percent() == 100 && f.shake()[0] == 0 && f.shake()[1] == 0);
    const BlowFeel heavy{0.09, 5, 3.0, 0.2, 0}, light{0.03, 15, 1.5, 0.1, 0};
    f.land(heavy);
    f.land(light);  // the pellet after it does not cut it short
    SH_CHECK(f.clock_percent() == 5);
    f.step(0.05);
    SH_CHECK(f.clock_percent() == 5);
    f.step(0.05);
    SH_CHECK(f.clock_percent() == 100);
    for (int i = 0; i < 6; ++i) {
        const auto s = f.shake();
        SH_CHECK(std::abs(s[0]) <= 3 && std::abs(s[1]) <= 3);
        f.step(0.02);
    }
    SH_CHECK(f.shake()[0] == 0 && f.shake()[1] == 0);
}

SH_TEST(modern_play_slowed_clock_never_stops) {
    SH_CHECK(slowed(0, 10) == 0 && slowed(68, 100) == 68 && slowed(68, 10) == 6 && slowed(4, 5) == 1);
}
