// The rules of a multiplayer game (engine/coop): gamedata/config/coop.json reads, a typo is refused instead of
// ignored, map events are classified as docs/coop/rules.md says, the gathering check counts only living players, and
// a partner's body blends between the states that arrived, and a monster picks its target by the scored rule.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "engine/coop/coop_rules.h"
#include "engine/coop/remote_body.h"
#include "framework/sh_test.h"

namespace coop = sh::coop;

namespace {

constexpr std::int32_t kFullHealth = 100 * 4096;

std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace

SH_TEST(coop_base_rules_read) {
    const std::string text = read_text(std::string(SH_PROJECT_ROOT) + "/gamedata/config/coop.json");
    SH_CHECK(!text.empty());
    const sh::Result<coop::Rules> rules = coop::parse_rules(text);
    SH_CHECK(rules);
    if (!rules) return;
    const coop::Rules& r = rules.value();
    SH_CHECK(r.max_players == 16);
    SH_CHECK(r.playable("Harry") != nullptr);
    SH_CHECK(r.playable("Cybil") != nullptr);
    SH_CHECK(r.joiner_character == "Cybil");
    SH_CHECK(r.starting_kit.size() >= 4);
    // A kit entry without a count takes the item's own (the handgun comes with a full magazine); a stated one stays.
    for (const coop::KitItem& k : r.starting_kit) {
        if (k.item == "Handgun") SH_CHECK(k.count == 0);
        if (k.item == "HandgunBullets") SH_CHECK(k.count == 15);
    }
    SH_CHECK(r.roles_by_group.at("health") == coop::ItemRole::Consumable);
    SH_CHECK(r.roles_by_group.at("guns") == coop::ItemRole::Weapon);
    SH_CHECK(r.roles_by_group.at("keys") == coop::ItemRole::Story);
    // Players go through doors alone; the story's own gates are in the game's Lua (sh.coop.gather).
    SH_CHECK(r.map_door.play == coop::EventPlay::Local);
    SH_CHECK(r.player_radius == 1228);  // 0.3 m truncated as Q12() is
    SH_CHECK(r.enemy_blend == 1024);
    // A shared new game starts at the cafe door on the town's streets, with the cafe's story done.
    SH_CHECK(r.start_map == "map2_s00");
    SH_CHECK(r.start_point == 1);
    SH_CHECK(!r.start_flags.empty());
    SH_CHECK(r.start_paper_maps == std::vector<std::string>{"OldTown"});  // the map Harry takes in the cafe
    SH_CHECK(r.friendly_fire_percent == 10);
    SH_CHECK(r.friendly_fire_steps.front() == 10 && r.friendly_fire_steps.back() == 500);
    SH_CHECK(r.monster_health_percent == 100);
    SH_CHECK(r.revive_health_percent == 50);
    SH_CHECK(r.monster_health_steps.front() == 50 && r.monster_health_steps.back() == 500);
    // An elevator ride is the rider's own: a shared flag of it would move every partner on the map along.
    SH_CHECK(std::find(r.own_flags.begin(), r.own_flags.end(), "HospitalElevatorGoingTo1F") != r.own_flags.end());
    // So is the way into a boss's arena (the mall's fence, the amusement park's door): shared, it would leave a partner
    // who comes later no way in while the boss's gate waits for him.
    for (const char* arena :
         {"M4S03_FenceSteppedOn", "M4S03_FenceFallen", "M4S03_TwinfeelerArenaEntered", "M6S04_CybilBossArenaEntered"}) {
        SH_CHECK(std::find(r.own_flags.begin(), r.own_flags.end(), arena) != r.own_flags.end());
    }
    // The stairwell passage's flag is cleared by whoever stands behind it: shared, the players would undo each other.
    SH_CHECK(std::find(r.own_flags.begin(), r.own_flags.end(), "TownStairwellEntryTriggered") != r.own_flags.end());
    std::string flags;
    for (const auto& f : std::filesystem::directory_iterator(std::string(SH_PROJECT_ROOT) + "/gamedata/flags")) {
        flags += read_text(f.path().string());
    }
    for (const std::string& f : r.own_flags) SH_CHECK(flags.find("\"" + f + "\": {") != std::string::npos);
}

// The story's gates and scenes of the base game's Lua name events that exist: a handler of the map's handlers.json,
// or a flag of gamedata/flags (an event without a handler goes by the flag it sets).
SH_TEST(coop_story_tables_name_real_events) {
    const std::string root = SH_PROJECT_ROOT;
    const std::string lua = read_text(root + "/gamedata/scripts/game.lua");
    std::string flags;
    for (const auto& f : std::filesystem::directory_iterator(root + "/gamedata/flags")) {
        flags += read_text(f.path().string());
    }
    int named = 0;
    for (const char* table : {"STORY_GATES", "STORY_SCENES"}) {
        const std::size_t begin = lua.find(std::string("local ") + table + " = {");
        SH_CHECK(begin != std::string::npos);
        if (begin == std::string::npos) continue;
        const std::size_t end = lua.find("\n}\n", begin);
        const std::string body = lua.substr(begin, end - begin);
        const std::regex map_entry(R"((map\d_s\d\d) = \{([^}]*)\})");
        const std::regex key(R"((\w+) = )");
        for (std::sregex_iterator m(body.begin(), body.end(), map_entry), last; m != last; ++m) {
            const std::string map = (*m)[1];
            const std::string handlers = read_text(root + "/gamedata/maps/" + map + "/handlers.json");
            const std::string keys = (*m)[2];
            for (std::sregex_iterator k(keys.begin(), keys.end(), key); k != last; ++k) {
                const std::string name = (*k)[1];
                const bool found = handlers.find("\"name\": \"" + name + "\"") != std::string::npos ||
                                   flags.find("\"" + name + "\": {") != std::string::npos;
                if (!found) std::fprintf(stderr, "  %s %s: no such handler or flag\n", map.c_str(), name.c_str());
                SH_CHECK(found);
                ++named;
            }
        }
    }
    SH_CHECK(named >= 20);
}

SH_TEST(coop_rules_refuse_typos_and_bad_values) {
    const char* base = R"({"characters": [{"id": "Harry"}, {"id": "Cybil"}])";
    SH_CHECK(coop::parse_rules(std::string(base) + "}"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "max_player": 4})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "max_players": 0})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "max_players": 17})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "roles_by_group": {"ammo": "food"}})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "events": {"map_door": {"play": "portal"}}})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "joiner_character": "Dahlia"})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "new_game": {"flags": "M0S01_CafeCutsceneDone"}})"));
    // Players placed together stand on one point: there is no distance between them to choose.
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "new_game": {"spacing_m": 1.0}})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "late_join": {"distance_m": 1.0}})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "new_game": {"point": 300}})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "base_story_map": "map0_s01"})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "own_flags": "HospitalElevatorGoingTo1F"})"));
    SH_CHECK(!coop::parse_rules(std::string(base) + R"(, "own_flags": [1]})"));
    SH_CHECK(!coop::parse_rules(R"({"characters": []})"));
    SH_CHECK(!coop::parse_rules("{"));
    // A description and keys starting with _ are notes, never refused.
    SH_CHECK(coop::parse_rules(std::string(base) + R"(, "description": "x", "_note": 1})"));
}

SH_TEST(coop_event_rules_by_map_handler_shape_and_door) {
    coop::Rules rules;
    rules.play_by_shape["cutscene"] = coop::EventPlay::Gather;
    rules.play_by_handler["MapEvent_Special"] = coop::EventPlay::Door;
    const sh::Result<coop::MapRules> map = coop::parse_map_rules(R"({"events": {"MapEvent_Special": {"play": "local"}, "mod:Bell": {"play": "gather"}}})");
    SH_CHECK(map);
    const coop::MapRules* m = map ? &map.value() : nullptr;

    SH_CHECK(coop::event_rule(rules, m, "", "MapEvent_Special", "cutscene", true).play == coop::EventPlay::Local);
    SH_CHECK(coop::event_rule(rules, m, "mod:Bell", "", "script", false).play == coop::EventPlay::Gather);
    SH_CHECK(coop::event_rule(rules, nullptr, "", "MapEvent_Special", "cutscene", false).play == coop::EventPlay::Door);
    const coop::EventRule scene = coop::event_rule(rules, m, "", "MapEvent_Cafe", "cutscene", false);
    SH_CHECK(scene.play == coop::EventPlay::Gather);
    SH_CHECK(scene.hide_partners);
    const coop::EventRule door = coop::event_rule(rules, m, "", "", "", true);
    SH_CHECK(door.play == coop::EventPlay::Door);
    SH_CHECK(door.radius == rules.map_door.radius);
    SH_CHECK(coop::event_rule(rules, m, "", "", "script", false).play == coop::EventPlay::Local);

    SH_CHECK(!coop::parse_map_rules(R"({"events": {"MapEvent_Door": {"play": "portal"}}})"));
    SH_CHECK(!coop::parse_map_rules(R"({"events": {"12": {"play": "door"}}})"));
}

SH_TEST(coop_monster_target_rule_reads_and_validates) {
    const std::string text = read_text(std::string(SH_PROJECT_ROOT) + "/gamedata/config/coop.json");
    const sh::Result<coop::Rules> rules = coop::parse_rules(text);
    SH_CHECK(rules);
    if (!rules) return;
    // The base data: the nearest first, a wounded player 2 m nearer at no health, the attacker 4 m nearer for 8 s, a
    // switch only 2 m clearer and 1.5 s after the last.
    const coop::TargetRule& t = rules.value().monster_target;
    SH_CHECK(t.distance_weight == 1.0);
    SH_CHECK(t.wounded_bonus == 2 * 4096);
    SH_CHECK(t.attacker_bonus == 4 * 4096);
    SH_CHECK(t.attacker_ms == 8000);
    SH_CHECK(t.switch_margin == 2 * 4096);
    SH_CHECK(t.hold_ms == 1500);
    SH_CHECK(t.hunt_ms == 3000);
    SH_CHECK(t.hunt_radius == 12 * 4096);
    // A copy takes its owner's new state as the report that changed it comes, and leaves a state its own AI chose
    // after 0.3 s.
    SH_CHECK(t.copy_follow_ms == 300);
    SH_CHECK(t.copy_catch_ms == 0);
    // A joiner holds his world after 2 s without the host and gives up after 20 s; a game that stopped without leaving
    // takes its place again for a minute.
    SH_CHECK(rules.value().host_silent_ms == 2000);
    SH_CHECK(rules.value().host_wait_ms == 20000);
    SH_CHECK(rules.value().rejoin_ms == 60000);
    const std::string net = R"({"characters": [{"id": "Harry"}, {"id": "Cybil"}], "network": )";
    SH_CHECK(!coop::parse_rules(net + R"({"host_silent_s": 5, "host_wait_s": 3}})"));  // the wait outlasts the silence
    SH_CHECK(!coop::parse_rules(net + R"({"rejoin_s": 600}})"));
    SH_CHECK(coop::parse_rules(net + R"({"host_silent_s": 1, "host_wait_s": 30}})"));

    const std::string base = R"({"characters": [{"id": "Harry"}, {"id": "Cybil"}], "monster_target": )";
    const sh::Result<coop::Rules> custom =
        coop::parse_rules(base + R"({"distance_weight": 0.5, "wounded_m": 0, "hold_s": 0.25}})");
    SH_CHECK(custom);
    if (custom) {
        SH_CHECK(custom.value().monster_target.distance_weight == 0.5);
        SH_CHECK(custom.value().monster_target.wounded_bonus == 0);
        SH_CHECK(custom.value().monster_target.hold_ms == 250);
        SH_CHECK(custom.value().monster_target.attacker_ms == 8000);  // what the file leaves out keeps its default
    }
    SH_CHECK(!coop::parse_rules(base + R"({"distance_weight": 0}})"));  // the distance must always count
    SH_CHECK(!coop::parse_rules(base + R"({"distance_weight": "near"}})"));
    SH_CHECK(!coop::parse_rules(base + R"({"wounded_m": -1}})"));
    SH_CHECK(!coop::parse_rules(base + R"({"hold_s": 120}})"));
    SH_CHECK(!coop::parse_rules(base + R"({"hunt_m": "far"}})"));
    SH_CHECK(!coop::parse_rules(base + R"({"hold_ms": 1500}})"));  // a typo is refused
    SH_CHECK(!coop::parse_rules(base + R"(4})"));
}

SH_TEST(coop_monster_copy_takes_the_lower_health_unless_the_owners_rose) {
    // A hit landed on the copy shows here ahead of the owner's report.
    SH_CHECK(coop::copy_health(20000, 25500, false, true) == 20000);
    SH_CHECK(coop::copy_health(25500, 20000, false, true) == 20000);
    // A boss whose script sets its health after the spawn: the owner's first report says 0, the next one the
    // full health; a copy that took the 0 would stay dead (and the bosses make their player unhurtable at 0).
    SH_CHECK(coop::copy_health(25500, 0, false, false) == 25500);
    SH_CHECK(coop::copy_health(0, 25500, true, true) == 25500);
    // Killed: the copy goes down with it.
    SH_CHECK(coop::copy_health(900, 0, false, true) == 0);
    // A copy killed here while the owner's still lives takes the monster; not one never set up, nor a shared death.
    SH_CHECK(coop::copy_died_first(0, 8086, true));
    SH_CHECK(!coop::copy_died_first(0, 8086, false));
    SH_CHECK(!coop::copy_died_first(0, 0, true));
    SH_CHECK(!coop::copy_died_first(7500, 8086, true));
}

SH_TEST(coop_room_percents_read_and_scale_monster_health) {
    const std::string base = R"({"characters": [{"id": "Harry"}, {"id": "Cybil"}])";
    const sh::Result<coop::Rules> r =
        coop::parse_rules(base + R"(, "monster_health_steps": [50, 100, 200], "monster_health_percent": 200})");
    SH_CHECK(r && r.value().monster_health_percent == 200);
    // A mod's steps alone keep the default among them.
    const sh::Result<coop::Rules> low = coop::parse_rules(base + R"(, "friendly_fire_steps": [50, 100]})");
    SH_CHECK(low && low.value().friendly_fire_percent == 50);
    SH_CHECK(!coop::parse_rules(base + R"(, "monster_health_steps": [100, 50]})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "monster_health_steps": []})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "monster_health_steps": [0, 100]})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "friendly_fire_steps": [10, 2000]})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "monster_health_percent": 40})"));
    // Every game sets a monster up the same: the Split Head's 25500 at 200 %, a dog's at 50 %, as alone at 100 %.
    SH_CHECK(coop::scaled_health(25500, 200) == 51000);
    SH_CHECK(coop::scaled_health(860161, 50) == 430080);
    SH_CHECK(coop::scaled_health(25500, 100) == 25500);
    SH_CHECK(coop::scaled_health(1, 50) == 1);  // a living monster stays alive
    SH_CHECK(coop::scaled_health(0, 500) == 0);
    SH_CHECK(coop::scaled_health(-1, 500) == -1);                // hidden (the Twinfeeler under the floor)
    SH_CHECK(coop::scaled_health(163840000, 500) == 819200000);  // the Incubus's health fits five times
    SH_CHECK(coop::nearest_step({50, 100, 200}, 140) == 100);
    SH_CHECK(coop::nearest_step({50, 100, 200}, 150) == 100);
    SH_CHECK(coop::nearest_step({50, 100, 200}, 999) == 200);
}

SH_TEST(coop_revive_beside_the_fallen_reads) {
    const std::string base = R"({"characters": [{"id": "Harry"}, {"id": "Cybil"}])";
    const sh::Result<coop::Rules> plain = coop::parse_rules(base + "}");
    SH_CHECK(plain && plain.value().revive_radius == 6144 && plain.value().revive_hold_ms == 3000);
    const sh::Result<coop::Rules> off =
        coop::parse_rules(base + R"(, "revive": {"beside_radius_m": 2, "beside_hold_s": 0}})");
    SH_CHECK(off && off.value().revive_radius == 8192 && off.value().revive_hold_ms == 0);
}

SH_TEST(coop_revive_health_percent_reads_and_validates) {
    const std::string base = R"({"characters": [{"id": "Harry"}, {"id": "Cybil"}])";
    const sh::Result<coop::Rules> plain = coop::parse_rules(base + "}");
    SH_CHECK(plain && plain.value().revive_health_percent == 50);
    const sh::Result<coop::Rules> full = coop::parse_rules(base + R"(, "revive": {"health_percent": 100}})");
    SH_CHECK(full && full.value().revive_health_percent == 100);
    SH_CHECK(!coop::parse_rules(base + R"(, "revive": {"health_percent": 0}})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "revive": {"health_percent": 101}})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "revive": {"health_percent": 50.5}})"));
    // The steps the host picks among in the lobby: rising, 1 to 100; a mod's steps alone keep the default among them.
    SH_CHECK(plain.value().revive_health_steps == std::vector<int>({10, 25, 50, 75, 100}));
    const sh::Result<coop::Rules> steps = coop::parse_rules(base + R"(, "revive": {"health_steps": [60, 80]}})");
    SH_CHECK(steps && steps.value().revive_health_percent == 60);
    SH_CHECK(!coop::parse_rules(base + R"(, "revive": {"health_steps": [50, 150]}})"));
    SH_CHECK(!coop::parse_rules(base + R"(, "revive": {"health_steps": [50, 25]}})"));
    SH_CHECK(coop::nearest_step(plain.value().revive_health_steps, 30) == 25);
}

SH_TEST(coop_monster_goes_for_the_best_scored_player) {
    const coop::TargetRule rule;  // the defaults, as the base data has them
    const auto at = [](int player, double metres, std::int32_t health = kFullHealth) {
        coop::TargetCandidate c;
        c.player = player;
        c.x = static_cast<std::int32_t>(metres * 4096);
        c.health = health;
        return c;
    };
    // The nearest first; nobody at all keeps what it had.
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 6), at(1, 3), at(2, 9)}, -1, 0, false) == 1);
    SH_CHECK(coop::pick_target(rule, 0, 0, {}, -1, 0, false) == -1);
    SH_CHECK(coop::pick_target(rule, 0, 0, {}, 2, 0, false) == 2);
    // A tie goes to the first listed (the host).
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 4), at(1, 4)}, -1, 0, false) == 0);
    // A wounded player counts nearer: at no health 2 m, at half health 1 m.
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 3), at(1, 4.5, 0)}, -1, 0, false) == 1);
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 3), at(1, 4.5, kFullHealth / 2)}, -1, 0, false) == 0);
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 3), at(1, 3.5, kFullHealth / 2)}, -1, 0, false) == 1);
    // The one who hurt it lately counts 4 m nearer.
    coop::TargetCandidate shooter = at(1, 6.5);
    shooter.hurt_it = true;
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 3), shooter}, -1, 0, false) == 1);
    // Hysteresis: its target keeps it unless another is more than 2 m nearer, and not within 1.5 s of the last change.
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 5), at(1, 3.5)}, 0, 10000, false) == 0);
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 5), at(1, 2.5)}, 0, 10000, false) == 1);
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 5), at(1, 2.5)}, 0, 1000, false) == 0);
    // A player it holds (a grab) keeps it, however near another stands.
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(0, 9), at(1, 0.5)}, 0, 10000, true) == 0);
    // A target who left (died, another map) gives it up at once, even within the hold time.
    SH_CHECK(coop::pick_target(rule, 0, 0, {at(1, 20), at(2, 30)}, 0, 0, false) == 1);
    // One in a scene counts only when nobody else plays; its target entering a scene gives it up at once.
    coop::TargetCandidate busy = at(0, 1);
    busy.busy = true;
    SH_CHECK(coop::pick_target(rule, 0, 0, {busy, at(1, 8)}, 0, 0, false) == 1);
    SH_CHECK(coop::pick_target(rule, 0, 0, {busy}, -1, 0, false) == 0);
    // The weights are data: with no hysteresis and the distance counting double, a wounded one 2 m off counts less.
    coop::TargetRule eager = rule;
    eager.switch_margin = 0;
    eager.hold_ms = 0;
    eager.distance_weight = 2.0;
    SH_CHECK(coop::pick_target(eager, 0, 0, {at(0, 2), at(1, 2.9, 0)}, 0, 0, false) == 1);
    SH_CHECK(coop::target_score(eager, 0, 0, at(1, 2.9, 0)) < coop::target_score(eager, 0, 0, at(0, 2)));
}

SH_TEST(coop_everyone_near_counts_the_living) {
    const std::int32_t r = 5 * 4096;
    std::vector<coop::PlayerSpot> players{{0, 0, true, true}, {3 * 4096, 3 * 4096, true, true}};
    SH_CHECK(coop::everyone_near(players, 0, 0, r));
    players.push_back({20 * 4096, 0, true, true});
    SH_CHECK(!coop::everyone_near(players, 0, 0, r));
    players.back().alive = false;  // the dead do not hold the others back
    SH_CHECK(coop::everyone_near(players, 0, 0, r));
    players.push_back({0, 0, true, false});  // alive on another map
    SH_CHECK(!coop::everyone_near(players, 0, 0, r));
}

SH_TEST(coop_bone_rotation_survives_the_wire) {
    // 90 degrees about Y in the game's Q12 matrix.
    const std::int16_t m[3][3] = {{0, 0, 4096}, {0, 4096, 0}, {-4096, 0, 0}};
    const std::array<std::int16_t, 4> q = coop::quaternion_of(m);
    SH_CHECK(q[3] >= 0);
    std::int16_t back[3][3];
    coop::matrix_of(q, back);
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) SH_CHECK(back[r][c] - m[r][c] <= 2 && m[r][c] - back[r][c] <= 2);
    const std::int16_t identity[3][3] = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}};
    const std::array<std::int16_t, 4> qi = coop::quaternion_of(identity);
    SH_CHECK(qi[0] == 0 && qi[1] == 0 && qi[2] == 0 && qi[3] == 16384);
}

SH_TEST(coop_bone_rotation_leaves_the_size_out) {
    // The same turn on a body at 108 % (harry_size): the partner gets the turn alone.
    const std::int16_t sized[3][3] = {{0, 0, 4424}, {0, 4424, 0}, {-4424, 0, 0}};
    const std::int16_t plain[3][3] = {{0, 0, 4096}, {0, 4096, 0}, {-4096, 0, 0}};
    const std::array<std::int16_t, 4> a = coop::quaternion_of(sized);
    const std::array<std::int16_t, 4> b = coop::quaternion_of(plain);
    for (std::size_t i = 0; i < a.size(); ++i) SH_CHECK(a[i] - b[i] <= 2 && b[i] - a[i] <= 2);
}

SH_TEST(coop_remote_body_blends_between_states) {
    coop::RemoteBody body;
    coop::BodyState out;
    SH_CHECK(!body.sample(1000, 100, out));
    coop::BodyState a;
    a.at_ms = 1000;
    a.map = "map0_s01";
    a.x = 0;
    a.yaw = 4090;
    coop::BodyState b = a;
    b.at_ms = 1100;
    b.x = 4096;
    b.yaw = 10;  // across the wrap: the short way round
    body.push(a);
    body.push(b);
    SH_CHECK(body.sample(1150, 100, out));
    SH_CHECK(out.x == 2048);
    SH_CHECK(out.yaw == 4096 - 6 + 8 || out.yaw == 2);  // halfway from 4090 to 10 is 2
    SH_CHECK(body.sample(5000, 100, out));
    SH_CHECK(out.x == 4096);
    SH_CHECK(body.sample(900, 100, out));
    SH_CHECK(out.x == 0);
    coop::BodyState other = b;
    other.map = "map1_s00";
    other.at_ms = 1200;
    body.push(other);  // another map: no blending from the old one
    SH_CHECK(body.sample(1150, 100, out));
    SH_CHECK(out.map == "map1_s00");
}

// A player pulled into a partner's scene stands where the first state after the start put the partner.
SH_TEST(coop_remote_body_first_state_after_a_moment) {
    coop::RemoteBody body;
    SH_CHECK(body.first_after(0) == nullptr);
    coop::BodyState a;
    a.at_ms = 1000;
    a.map = "map4_s05";
    coop::BodyState b = a;
    b.at_ms = 1100;
    b.x = 4096;
    coop::BodyState c = b;
    c.at_ms = 1200;
    c.x = 8192;
    body.push(a);
    body.push(b);
    body.push(c);
    SH_CHECK(body.first_after(1000) != nullptr && body.first_after(1000)->x == 4096);
    SH_CHECK(body.first_after(999) != nullptr && body.first_after(999)->x == 0);
    SH_CHECK(body.first_after(1200) == nullptr);
}

SH_TEST(coop_numbered_names) {
    using V = std::vector<std::string>;
    SH_CHECK(coop::numbered_names(V{"Harry", "Cybil"}, 32) == (V{"Harry", "Cybil"}));
    SH_CHECK(coop::numbered_names(V{"Harry", "Cybil", "Harry", "harry"}, 32) ==
             (V{"Harry 1", "Cybil", "Harry 2", "harry 3"}));
    SH_CHECK(coop::numbered_names(V{"Bob", "Bob"}, 32) == (V{"Bob 1", "Bob 2"}));
    // Cut to fit, never inside a character.
    SH_CHECK(coop::numbered_names(V{"abcd\xc3\xa9", "abcd\xc3\xa9"}, 7) == (V{"abcd 1", "abcd 2"}));
    SH_CHECK(coop::numbered_names(V{"ab\xc3\xa9x", "ab\xc3\xa9x"}, 5) == (V{"ab 1", "ab 2"}));
    SH_CHECK(coop::numbered_names(V{"ab\xc3\xa9x", "ab\xc3\xa9x"}, 6) == (V{"ab\xc3\xa9 1", "ab\xc3\xa9 2"}));
}

SH_TEST(coop_cheat_groups_and_named_players) {
    // The console's cheat groups (the coop_* debug commands among them) are what a session without cheats refuses.
    for (const char* g : {"cheats", "items", "characters", "story", "world", "debug", "camera", "coop_debug"}) {
        SH_CHECK(coop::cheat_group(g));
    }
    for (const char* g : {"coop", "graphics", "game", "", "coop_debugx"}) SH_CHECK(!coop::cheat_group(g));

    const std::vector<std::pair<int, std::string>> players = {{0, "Harry 1"}, {1, "Cybil"}, {3, "Harry 2"}};
    using V = std::vector<int>;
    SH_CHECK(coop::named_players("1", players, 0, true) == V{1});
    SH_CHECK(coop::named_players("3", players, 0, true) == V{3});
    SH_CHECK(coop::named_players("2", players, 0, true).empty());
    SH_CHECK(coop::named_players("cybil", players, 0, true) == V{1});
    SH_CHECK(coop::named_players("HARRY 2", players, 0, true) == V{3});
    SH_CHECK(coop::named_players("Harry", players, 0, true).empty());
    SH_CHECK(coop::named_players("all", players, 0, true) == (V{1, 3}));
    SH_CHECK(coop::named_players("ALL", players, 1, true) == (V{0, 3}));
    SH_CHECK(coop::named_players("all", players, 0, false).empty());
    SH_CHECK(coop::named_players("", players, 0, true).empty());
}
