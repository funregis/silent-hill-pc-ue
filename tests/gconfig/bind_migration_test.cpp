// SPDX-License-Identifier: GPL-3.0-or-later
// Binds whose built-in value changed (config_keys.h kBindMigrations): an old file holding the old value moves to
// the new one, a value the player chose stays.

#include "engine/config/config_keys.h"
#include "framework/sh_test.h"

#include <string_view>

namespace {

const sh::config::SchemeBind* scheme_bind(std::string_view key) {
    for (const sh::config::SchemeBind& b : sh::config::kSchemeBinds) {
        if (b.key == key) return &b;
    }
    return nullptr;
}

}  // namespace

SH_TEST(bind_migration_quick_turn_becomes_both_shoulders) {
    const sh::config::SchemeBind* turn = scheme_bind("pad_quick_turn");
    SH_CHECK(turn != nullptr);
    SH_CHECK(turn->classic == "leftshoulder+rightshoulder");
    SH_CHECK(turn->altcam == "leftshoulder");
    // The side steps it is made of are the classic scheme's L1 and R1.
    SH_CHECK(scheme_bind("pad_l1")->classic == "leftshoulder" && scheme_bind("pad_r1")->classic == "rightshoulder");

    bool found = false;
    for (const sh::config::BindMigration& m : sh::config::kBindMigrations) {
        // A migration ends on the present built-in value, under a version the game stamps.
        const sh::config::SchemeBind* b = scheme_bind(m.key);
        SH_CHECK(b != nullptr && b->slot == m.slot);
        SH_CHECK((m.altcam ? b->altcam : b->classic) == m.now);
        SH_CHECK(m.version <= sh::config::kConfigVersion);
        SH_CHECK(m.now.size() < sizeof(sh::config::BindSlot));
        if (m.key != "pad_quick_turn") continue;
        found = true;
        SH_CHECK(!m.altcam && m.version == 12);
        SH_CHECK(sh::config::bind_migrates(m, 11, "leftshoulder"));
        SH_CHECK(sh::config::bind_migrates(m, 0, "leftshoulder"));    // a file with no version
        SH_CHECK(!sh::config::bind_migrates(m, 12, "leftshoulder"));  // chosen after the change
        SH_CHECK(!sh::config::bind_migrates(m, 11, "y"));             // the player's own
        SH_CHECK(!sh::config::bind_migrates(m, 11, "NONE"));
    }
    SH_CHECK(found);
}

// The weapon and the healing got buttons: a file that never bound them takes those, a chosen button stays.
SH_TEST(bind_migration_cycle_and_heal_leave_unbound) {
    int seen = 0;
    for (const sh::config::BindMigration& m : sh::config::kBindMigrations) {
        if (m.key != "pad_cycle_weapons" && m.key != "pad_quick_heal") continue;
        ++seen;
        SH_CHECK(sh::config::bind_migrates(m, 13, "NONE"));
        SH_CHECK(!sh::config::bind_migrates(m, 13, "guide"));
        SH_CHECK(!sh::config::bind_migrates(m, 14, "NONE"));  // unbound by the player since
    }
    SH_CHECK(seen == 4);
}

// The wheel took the left stick's click from the dodge, a double press of LB or RB now; the right one
// changes the camera.
SH_TEST(bind_migration_stick_clicks) {
    int seen = 0;
    for (const sh::config::BindMigration& m : sh::config::kBindMigrations) {
        if (m.version != 15) continue;
        ++seen;
        SH_CHECK(sh::config::bind_migrates(m, 14, m.was));
        SH_CHECK(!sh::config::bind_migrates(m, 14, "guide"));
    }
    SH_CHECK(seen == 4);
    const auto both = [](std::string_view key, std::string_view value) {
        return scheme_bind(key)->classic == value && scheme_bind(key)->altcam == value;
    };
    SH_CHECK(both("pad_weapon_wheel", "leftstick"));
    SH_CHECK(both("pad_change_cam", "rightstick"));
    SH_CHECK(both("pad_dodge", "NONE"));
}
