// SPDX-License-Identifier: GPL-3.0-or-later
//
// The console's debug commands of a multiplayer session (docs/coop/api.md section 5): where everyone is, moving,
// striking down, reviving, healing and giving to any player, whom a player who is out watches, the flags compared with
// the host's, a map event started as its trigger would start it, and whom the monsters go for. They are cheats: in a
// session they run only when its host allowed cheats (the console's gate, group coop_debug), and a game takes
// another's cheat (net::Cheat) only then.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "engine/console/instance.h"
#include "engine/coop/coop_rules.h"
#include "engine/debug/commands/command_kit.h"
#include "engine/game_state/game_state.h"
#include "engine/ids/game_numbers.h"
#include "engine/ids/ids.h"
#include "engine/log/sh_log.h"
#include "features/coop/coop_comms.h"
#include "features/coop/coop_data.h"
#include "features/coop/coop_session.h"
#include "i18n/localization.h"
#include "net/session/net_session.h"

namespace sh::features::coop {

namespace net = sh::net;
namespace gs = sh::game_state;

namespace {

using sh::console::Args;
using sh::console::ArgType;
using sh::console::Context;
using sh::debug::commands::add;
using sh::debug::commands::arg;
using sh::debug::commands::done;

constexpr double kQ12 = 4096.0;
constexpr std::int64_t kNearbyEnemies = 50 * 4096;  // coop_enemy_info: within 50 m, as killall

std::uint64_t now_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

std::uint32_t tick() { return static_cast<std::uint32_t>(gs::tick_count()); }

bool digits(const std::string& word) {
    return !word.empty() && std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// A line the command prints, and the same in the log (a scripted run reads it there).
void tell(Context& ctx, const std::string& line) {
    ctx.out.info(line);
    SH_LOG_INFO(GAME, "[COOP] %s", line.c_str());
}

// What another game's cheat prints, or a give run for it: into the log only.
class LogOutput final : public sh::console::Output {
public:
    void print(sh::console::Level, std::string_view line) override {
        SH_LOG_INFO(GAME, "[COOP] %.*s", static_cast<int>(line.size()), line.data());
    }
};

}  // namespace

struct DebugCommands {
    static Result<void> in_play(const Session& s) {
        if (!s.playing() || !s.net_) return Result<void>::fail("not in a multiplayer game");
        return Result<void>::ok();
    }

    // Every player of the session by index, this game's own among them.
    static std::vector<std::pair<int, std::string>> roster(const Session& s) {
        std::vector<std::pair<int, std::string>> out = {{s.local_index_, s.name_of(s.local_index_)}};
        for (const auto& [i, p] : s.partners_) out.emplace_back(i, s.name_of(i));
        std::sort(out.begin(), out.end());
        return out;
    }

    static Result<std::vector<int>> targets(const Session& s, const std::string& word, bool all_allowed) {
        const std::vector<int> found = sh::coop::named_players(word, roster(s), s.local_index_, all_allowed);
        if (found.empty()) {
            return Result<std::vector<int>>::fail(
                word == "all" && all_allowed ? "no other player" : "no player " + word + " (coop_status)");
        }
        return Result<std::vector<int>>::ok(found);
    }

    static net::Cheat cheat_for(net::CheatKind kind, int to) {
        net::Cheat c;
        c.kind = kind;
        c.to = static_cast<std::uint8_t>(to);
        return c;
    }

    // A cheat for another player: the host sends it to him, a joiner to the host, who passes it on.
    static void send_cheat(Session& s, net::Cheat c) {
        c.from = static_cast<std::uint8_t>(s.local_index_);
        s.net_->send(s.hosting_ ? c.to : 0, c, tick());
    }

    static std::string where(std::int32_t x, std::int32_t y, std::int32_t z) {
        char line[64];
        std::snprintf(line, sizeof(line), "%.2f %.2f %.2f", x / kQ12, y / kQ12, z / kQ12);
        return line;
    }

    static Result<void> tp(Context& ctx, const std::string& word) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const Result<std::vector<int>> who = targets(s, word, false);
        if (!who) return Result<void>::fail(who.error());
        const int i = who.value().front();
        if (i == s.local_index_) return Result<void>::fail("that is you");
        if (s.dead_) return Result<void>::fail("you are out: coop_revive yourself first");
        const Partner& p = s.partners_.at(i);
        if (!p.body.known()) return Result<void>::fail("nothing heard from " + p.name + " yet");
        const sh::coop::BodyState& b = p.body.newest();
        if (b.map != s.local_map()) {
            return Result<void>::fail(p.name + " is on " + b.map + ": coop_tp moves within this map only");
        }
        gs::place_player(b.x, b.z, &b.y);
        gs::set_chara_rotation_y(0, b.yaw);
        s.has_last_spot_ = false;
        s.watch_overlap(now_ms(), i);
        tell(ctx, "coop_tp: at " + p.name + "'s place " + where(b.x, b.y, b.z));
        return done();
    }

    static Result<void> bring(Context& ctx, const std::string& word) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const Result<std::vector<int>> who = targets(s, word, true);
        if (!who) return Result<void>::fail(who.error());
        if (s.dead_) return Result<void>::fail("you are out: coop_revive yourself first");
        const auto at = gs::chara_position(0);
        for (const int i : who.value()) {
            if (i == s.local_index_) continue;
            net::Cheat c = cheat_for(net::CheatKind::Bring, i);
            c.map = s.local_map();
            c.x = at.x;
            c.y = at.y;
            c.z = at.z;
            c.yaw = static_cast<std::int16_t>(gs::chara_rotation(0).y);
            send_cheat(s, c);
            s.watch_overlap(now_ms(), i);
            tell(ctx, "coop_bring: " + s.name_of(i) + " to " + c.map + " " + where(c.x, c.y, c.z));
        }
        return done();
    }

    static Result<void> kill(Context& ctx, const std::string& word) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const Result<std::vector<int>> who = targets(s, word, true);
        if (!who) return Result<void>::fail(who.error());
        for (const int i : who.value()) {
            if (i == s.local_index_) {
                if (s.dead_ || gs::chara_health(0) <= 0) return Result<void>::fail("you are down already");
                gs::set_chara_health(0, -4096);
            } else {
                net::Cheat c = cheat_for(net::CheatKind::Kill, i);
                send_cheat(s, c);
            }
            tell(ctx, "coop_kill: " + s.name_of(i) + " struck down");
        }
        return done();
    }

    static Result<void> revive(Context& ctx, const std::string& word) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const Result<std::vector<int>> who = targets(s, word, true);
        if (!who) return Result<void>::fail(who.error());
        int revived = 0;
        for (const int i : who.value()) {
            if (i == s.local_index_) {
                if (!s.dead_) continue;
                // Where he fell: a revive with no reviver's place.
                s.take_revive(i, net::Revive{static_cast<std::uint8_t>(i), 0, 0, 0});
            } else {
                if (s.partners_.at(i).alive) continue;
                const auto me = gs::chara_position(0);
                net::Revive r{static_cast<std::uint8_t>(i), me.x, me.z,
                              static_cast<std::int16_t>(gs::chara_rotation(0).y)};
                s.net_->send(s.hosting_ ? i : 0, r, tick());
                s.watch_overlap(now_ms(), i);
            }
            ++revived;
            tell(ctx, "coop_revive: " + s.name_of(i) + " back");
        }
        if (revived == 0) return Result<void>::fail("nobody of them is down");
        return done();
    }

    static Result<void> health(Context& ctx, const std::string& word, double value) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        if (!(value > 0.0)) return Result<void>::fail("a health above 0 (coop_kill is for 0)");
        const std::int32_t q12 = static_cast<std::int32_t>(std::min(value, 100.0) * kQ12);
        const Result<std::vector<int>> who = targets(s, word, true);
        if (!who) return Result<void>::fail(who.error());
        for (const int i : who.value()) {
            if (i == s.local_index_) {
                if (s.dead_ || gs::chara_health(0) <= 0) return Result<void>::fail("you are down: coop_revive first");
                gs::set_chara_health(0, q12);
            } else {
                net::Cheat c = cheat_for(net::CheatKind::Health, i);
                c.amount = q12;
                send_cheat(s, c);
            }
            char line[96];
            std::snprintf(line, sizeof(line), "coop_hp: %s to %.1f", s.name_of(i).c_str(), q12 / kQ12);
            tell(ctx, line);
        }
        return done();
    }

    static Result<void> give(Context& ctx, const std::string& word, const std::string& item, int count) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const int id = sh::ids::item_number(item.c_str());
        if (id < 0) return Result<void>::fail("no item " + item);
        if (count < 1 || count > 255) return Result<void>::fail("a count of 1 to 255");
        const std::string name = sh::ids::item_name(id);
        const Result<std::vector<int>> who = targets(s, word, true);
        if (!who) return Result<void>::fail(who.error());
        for (const int i : who.value()) {
            if (i == s.local_index_) {
                if (!ctx.registry.execute("give " + name + " " + std::to_string(count), ctx.out)) {
                    return Result<void>::fail("give refused");
                }
            } else {
                net::Cheat c = cheat_for(net::CheatKind::Give, i);
                c.item = name;
                c.amount = count;
                send_cheat(s, c);
            }
            tell(ctx, "coop_give: " + std::to_string(count) + " x " + name + " to " + s.name_of(i));
        }
        return done();
    }

    static Result<void> spectate(Context& ctx, const std::string& word) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        if (!s.dead_) return Result<void>::fail("only a player who is out watches (coop_kill yourself to try it)");
        const Result<std::vector<int>> who = targets(s, word, false);
        if (!who) return Result<void>::fail(who.error());
        const int i = who.value().front();
        const std::vector<int> list = s.watchable();
        if (std::find(list.begin(), list.end(), i) == list.end()) {
            return Result<void>::fail(s.name_of(i) + " cannot be watched now (down, away or on another map)");
        }
        if (s.watching_ != i) {
            s.watching_ = i;
            s.watched_view_.clear();
            s.watched_mode_ = 0;
        }
        tell(ctx, "coop_spectate: watching " + s.name_of(i));
        return done();
    }

    static Result<void> flags_diff(Context& ctx) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        char line[160];
        std::snprintf(line, sizeof(line), "coop_flags_diff: own sum %08x", s.flags_crc());
        std::string out = line;
        if (s.hosting_) {
            for (const auto& [i, p] : s.partners_) {
                const auto it = s.peer_flags_crc_.find(i);
                if (it == s.peer_flags_crc_.end()) {
                    out += ", " + p.name + " not heard yet";
                } else {
                    std::snprintf(line, sizeof(line), ", %s %08x%s", p.name.c_str(), it->second,
                                  it->second == s.flags_crc() ? " (same)" : " (differs: his game repairs itself)");
                    out += line;
                }
            }
            tell(ctx, out);
            return done();
        }
        if (s.host_flags_crc_) {
            std::snprintf(line, sizeof(line), ", the host's %08x", *s.host_flags_crc_);
            out += line;
        }
        tell(ctx, out);
        if (!s.flags_diff_.empty()) {
            tell(ctx,
                 "  last compare " + std::to_string((now_ms() - s.flags_diff_ms_) / 1000) + " s ago: " + s.flags_diff_);
        }
        // The host's whole set comes as a repair: its flags that differed are listed as it is taken.
        s.flags_diff_asked_ = true;
        s.net_->send(0, net::RepairRequest{1u << static_cast<int>(net::ChecksumPart::Flags)}, tick());
        tell(ctx, "  the host's flags asked for; run coop_flags_diff again for what differed");
        return done();
    }

    static Result<void> event(Context& ctx, const std::string& handler) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const std::string map = s.local_map();
        const MapData& md = map_data(map);
        if (handler.empty()) {
            std::string out = "coop_event: the handlers of " + s.local_map() + ":";
            for (const auto& [slot, h] : md.handlers) out += " " + h.name + "(" + std::to_string(slot) + ")";
            tell(ctx, out);
            return done();
        }
        int slot = -1;
        if (digits(handler)) slot = std::atoi(handler.c_str());
        for (const auto& [n, h] : md.handlers) {
            if (slot < 0 && sh::debug::commands::same_word(h.name, handler)) slot = n;
        }
        if (slot < 0)
            return Result<void>::fail("no handler " + handler + " on " + s.local_map() + " (coop_event lists them)");
        // The console's event command starts it through the session's gate, as the trigger would.
        if (!ctx.registry.execute("event slot " + std::to_string(slot), ctx.out)) {
            return Result<void>::fail("event refused");
        }
        return done();
    }

    static Result<void> enemy_info(Context& ctx) {
        Session& s = session();
        if (Result<void> r = in_play(s); !r) return r;
        const auto me = gs::chara_position(0);
        int shown = 0;
        for (const auto& [slot, e] : s.enemies_) {
            const auto at = gs::chara_position(slot);
            const double dx = static_cast<double>(at.x - me.x), dz = static_cast<double>(at.z - me.z);
            const double d = std::sqrt(dx * dx + dz * dz);
            if (d > static_cast<double>(kNearbyEnemies)) continue;
            char line[200];
            std::snprintf(line, sizeof(line), "slot %d %s, %.1f m, health %.1f, owner and target %d %s%s%s", slot,
                          e.chara.c_str(), d / kQ12, gs::chara_health(slot) / kQ12, e.owner, s.name_of(e.owner).c_str(),
                          e.hurt_by >= 0 ? ", hurt by " : "", e.hurt_by >= 0 ? s.name_of(e.hurt_by).c_str() : "");
            tell(ctx, line);
            ++shown;
        }
        tell(ctx, "coop_enemy_info: " + std::to_string(shown) + " monsters within 50 m");
        return done();
    }

    static void install(sh::console::Registry& registry);
};

// ---- another game's cheat -----------------------------------------------------------------------------------------

void Session::take_cheat(int peer, const net::Cheat& c) {
    // A session that allows no cheats takes none, whatever another game sent.
    if (!allow_cheats_) {
        SH_LOG_WARN(GAME, "[COOP] a cheat from player %d dropped: the room allows no cheats", peer);
        return;
    }
    const int from = hosting_ ? peer : c.from;
    if (hosting_ && c.to != local_index_) {
        if (partners_.count(c.to) == 0) return;
        net::Cheat relayed = c;
        relayed.from = static_cast<std::uint8_t>(peer);
        net_->send(c.to, relayed, tick());
        return;
    }
    if (c.to != local_index_) return;
    const std::string by = name_of(from);
    switch (c.kind) {
        case net::CheatKind::Bring:
            if (dead_ || c.map != local_map()) {
                SH_LOG_INFO(GAME, "[COOP] cheat: %s brings this player to %s, who is %s", by.c_str(), c.map.c_str(),
                            dead_ ? "out" : "on another map");
                return;
            }
            gs::place_player(c.x, c.z, &c.y);
            gs::set_chara_rotation_y(0, c.yaw);
            has_last_spot_ = false;
            watch_overlap(now_ms(), from);
            break;
        case net::CheatKind::Kill:
            if (dead_ || gs::chara_health(0) <= 0) return;
            gs::set_chara_health(0, -4096);
            break;
        case net::CheatKind::Health:
            if (dead_ || gs::chara_health(0) <= 0) return;
            gs::set_chara_health(0, std::min<std::int32_t>(c.amount, 100 * 4096));
            break;
        case net::CheatKind::Give: {
            const int id = sh::ids::item_number(c.item.c_str());
            if (id < 0) return;
            // The item's own name from this game's data: nothing of the message reaches the command line itself.
            LogOutput out;
            sh::console::global_registry().execute(
                "give " + std::string(sh::ids::item_name(id)) + " " + std::to_string(std::clamp(c.amount, 1, 255)),
                out);
            break;
        }
    }
    SH_LOG_INFO(GAME, "[COOP] cheat %d from %s (player %d) done here", static_cast<int>(c.kind), by.c_str(), from);
}

// ---- coop_status --------------------------------------------------------------------------------------------------

std::string Session::debug_describe() const {
    std::string out;
    char line[256];
    const auto me = gs::chara_position(0);
    std::snprintf(line, sizeof(line), "\n  you: %s %s, health %.1f%s", local_map().c_str(),
                  DebugCommands::where(me.x, me.y, me.z).c_str(), gs::chara_health(0) / kQ12, dead_ ? ", out" : "");
    out += line;
    if (dead_ && watching_ >= 0 && watching_ != kWatchingNobody) out += ", watching " + name_of(watching_);
    for (const auto& [i, p] : partners_) {
        if (!p.body.known()) continue;
        const sh::coop::BodyState& b = p.body.newest();
        std::snprintf(line, sizeof(line), "\n  %d %s: %s %s, health %.1f", i, p.name.c_str(), b.map.c_str(),
                      DebugCommands::where(b.x, b.y, b.z).c_str(), p.health / kQ12);
        out += line;
        if (const auto it = spectating_.find(i); it != spectating_.end() && it->second >= 0) {
            out += ", watching " + name_of(it->second);
        }
    }
    std::snprintf(line, sizeof(line), "\n  flags sum %08x", flags_crc());
    out += line;
    if (host_flags_crc_) {
        std::snprintf(line, sizeof(line), ", the host's %08x", *host_flags_crc_);
        out += line;
    }
    for (const auto& [i, crc] : peer_flags_crc_) {
        if (partners_.count(i) == 0) continue;
        std::snprintf(line, sizeof(line), ", %d's %08x", i, crc);
        out += line;
    }
    return out;
}

// ---- the commands -------------------------------------------------------------------------------------------------

void DebugCommands::install(sh::console::Registry& registry) {
    // Each command's failure is printed with its name, as the other coop_* commands print theirs.
    const auto run = [](const char* name, Result<void> r, Context&) {
        return r ? r : Result<void>::fail(std::string(name) + ": " + r.error());
    };
    const auto player = [](const char* help) { return arg("player", ArgType::String, false, help); };
    add(registry, "coop_tp", "coop_debug", "go to a player's place (on this map)",
        {player("an index or a name (coop_status)")},
        [run](Context& ctx, const Args& a) { return run("coop_tp", tp(ctx, a.str(0)), ctx); });
    add(registry, "coop_bring", "coop_debug", "bring a player, or all, to this player's place",
        {player("an index, a name or all")},
        [run](Context& ctx, const Args& a) { return run("coop_bring", bring(ctx, a.str(0)), ctx); });
    add(registry, "coop_kill", "coop_debug", "strike a player down (yourself too)", {player("an index, a name or all")},
        [run](Context& ctx, const Args& a) { return run("coop_kill", kill(ctx, a.str(0)), ctx); });
    add(registry, "coop_revive", "coop_debug", "revive a player who is out (yourself where you fell)",
        {player("an index, a name or all")},
        [run](Context& ctx, const Args& a) { return run("coop_revive", revive(ctx, a.str(0)), ctx); });
    add(registry, "coop_hp", "coop_debug", "set a player's health (1 to 100)",
        {player("an index, a name or all"), arg("health", ArgType::Float, false, "1 to 100")},
        [run](Context& ctx, const Args& a) { return run("coop_hp", health(ctx, a.str(0), a.number(1)), ctx); });
    // coop_give keeps its form of the Give window (an item for the nearest partner, no cheat); with a player first it
    // is the cheat, an item from nowhere for him.
    add(registry, "coop_give", "coop",
        "hand an item to the nearest partner (as Give in the inventory); coop_give <player> <item> [n]: a cheat, an "
        "item from nowhere for any player",
        {arg("what", ArgType::String, false, "item name, or a player (an index, a name or all) for the cheat"),
         arg("item", ArgType::String, true, "a count, or the cheat's item"),
         arg("count", ArgType::Int, true, "the cheat's count, default 1")},
        [run](Context& ctx, const Args& a) -> Result<void> {
            if (!a.has(1) || digits(a.str(1))) {
                const Result<void> r = session().give(a.str(0), a.has(1) ? std::atoi(a.str(1).c_str()) : 1);
                if (!r) ctx.out.error("coop_give: " + r.error());
                return r;
            }
            if (Session::cheats_blocked()) {
                return run("coop_give", Result<void>::fail(sh::i18n::ui_text("ui.coop.cheats_off")), ctx);
            }
            return run("coop_give", give(ctx, a.str(0), a.str(1), static_cast<int>(a.integer(2, 1))), ctx);
        });
    add(registry, "coop_spectate", "coop_debug", "a player who is out watches this player",
        {player("an index or a name")},
        [run](Context& ctx, const Args& a) { return run("coop_spectate", spectate(ctx, a.str(0)), ctx); });
    add(registry, "coop_flags_diff", "coop_debug",
        "compare the event flags with the host's (a joiner takes the host's set and names what differed)", {},
        [run](Context& ctx, const Args&) { return run("coop_flags_diff", flags_diff(ctx), ctx); });
    add(registry, "coop_event", "coop_debug",
        "start a map event by its handler, as its trigger would; alone, list them",
        {arg("handler", ArgType::String, true, "a handler's name or slot of this map")},
        [run](Context& ctx, const Args& a) { return run("coop_event", event(ctx, a.str(0)), ctx); });
    add(registry, "coop_enemy_info", "coop_debug",
        "the monsters within 50 m: whose game runs each and whom it goes for", {},
        [run](Context& ctx, const Args&) { return run("coop_enemy_info", enemy_info(ctx), ctx); });
    registry.add_topic("coop_debug", "the multiplayer debug commands and their gate", [](Context& ctx) {
        for (const char* line :
             {"Multiplayer debug commands (docs/coop/api.md section 5). In a session they run only when the",
              "host allowed cheats (Allow cheats, coop_cheats 1); a game takes another's cheat only then. A player",
              "is an index or a name as coop_status shows them; 'all' is every other player.",
              "  coop_status                      players, maps, places, health, pings, watching, flag sums",
              "  coop_tp <player>                 go to his place (this map)",
              "  coop_bring <player|all>          bring him here", "  coop_kill <player|all>           strike down",
              "  coop_revive <player|all>         revive one who is out",
              "  coop_hp <player|all> <1-100>     set health",
              "  coop_give <player|all> <item> [n]  an item from nowhere",
              "  coop_spectate <player>           whom to watch while out",
              "  coop_flags_diff                  the flags against the host's",
              "  coop_event [handler]             start a map event as its trigger would; alone, list",
              "  coop_enemy_info                  monsters within 50 m: owner and target",
              "  spawn <character>                a monster in front of you (this game only)"}) {
            ctx.out.info(line);
        }
    });
}

void register_debug_commands(sh::console::Registry& registry) { DebugCommands::install(registry); }

}  // namespace sh::features::coop
