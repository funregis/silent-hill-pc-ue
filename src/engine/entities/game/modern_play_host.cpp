// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/entities/game/modern_play_host.h"

#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

#include "engine/config/pc_config.h"
#include "engine/coop/coop_link.h"
#include "engine/effects/map_lighting.h"
#include "engine/game_state/game_ids.h"
#include "engine/game_state/game_state.h"
#include "engine/game_state/save_record.h"
#include "engine/game_state/session.h"
#include "engine/log/sh_log.h"
#include "engine/loop/frame_view.h"
#include "engine/mods/data_reload.h"
#include "engine/player/harry_states.h"
#include "engine/player/player.h"
#include "engine/runtime/game_hooks.h"
#include "engine/vfs/vfs_data_json.h"

namespace sh::play {

namespace {

using V = sh::game::PlayerVar;
using sh::game::session;

// A press waits this long for a moment Harry can answer it in.
constexpr double kPressKept = 0.12;
constexpr std::int32_t kSneakSpeed = 9216;  // Q12 m/s: above his walk, below every run

struct State {
    Dodge dodge;
    HitFeel feel;
    double pressed = 0.0;
    DodgeWay asked = DodgeWay::Back;
    DodgeWay way = DodgeWay::Back;  // of the one that runs
    bool wheel = false;
};

State& state() {
    static State s;
    return s;
}

bool shared_game() {
    const auto keep_running = sh::coop::link().keep_world_running;
    return keep_running != nullptr && keep_running();
}

bool in_play() {
    return session().game.game_state == sh::game::game_state::kInGame &&
           session().sys_state() == sh::game::sys_state::kGameplay && session().player.control_disabled == 0;
}

bool can_dodge() {
    const sh::game::Player& p = sh::game::player();
    const std::int64_t upper = p.get(V::UpperBody);
    return p.get(V::Health) > 0 && p.get(V::State) <= sh::game::harry::state::kCombat && p.get(V::WalkRunBlend) == 0 &&
           !p.hopping_back() && p.get(V::LowerBody) != sh::game::harry::lower::kJumpBackward &&
           upper != sh::game::harry::upper::kAttack && upper != sh::game::harry::upper::kReload;
}

// Counted, since a thing given away leaves its empty place in the list.
bool carries(int item) {
    for (const sh::game::SaveItem& it : sh::game::save_record().items) {
        if (it.item == item && it.count > 0) return true;
    }
    return false;
}

bool sneaking() {
    // Both switches start on, before he has the things.
    const bool radio = sh::game_state::radio_on() && carries(sh::game_state::item::kPocketRadio);
    const bool lamp = sh::effects::map_lighting().flashlight_on() && carries(sh::game_state::item::kFlashlight);
    return sh::config::settings().stealth != 0 && !radio && !lamp &&
           std::abs(session().system.characters.player.move_speed) < kSneakSpeed;
}

}  // namespace

const ModernPlayData& data() {
    static ModernPlayData s_data;
    static std::uint32_t s_epoch = sh::mods::kNeverRead;
    if (sh::mods::data_stale(s_epoch)) {
        s_data = ModernPlayData{};
        if (const std::optional<std::string> text = ShVfs_ReadDataJsonText("config/modern_play.json"); !text) {
            SH_LOG_ERROR(GAME, "gamedata/config/modern_play.json is missing: the built-in numbers are used");
        } else if (sh::Result<ModernPlayData> parsed = ModernPlayData::parse(*text); parsed) {
            s_data = std::move(parsed.value());
        } else {
            SH_LOG_ERROR(GAME, "%s", parsed.error().c_str());
        }
    }
    return s_data;
}

void request_dodge(DodgeWay way) {
    if (sh::config::settings().dodge == 0) return;
    state().pressed = kPressKept;
    state().asked = way;
}

void before_player_tick() {
    State& s = state();
    const double seconds = sh::loop::frame_delta() / 4096.0;
    if (seconds <= 0.0) return;
    if (!in_play() || sh::game::player().get(V::Health) <= 0) {
        s.dodge.stop();
        s.pressed = 0.0;
        return;
    }
    const sh::entities::CharacterRecord& harry = session().system.characters.player;
    if (s.pressed > 0.0) {
        if (can_dodge() && s.dodge.start(data())) {
            s.way = s.asked;
            if (s.way == DodgeWay::Back) {
                sh::game::player().hop_back();
            } else {
                sh::game::player().hop_side(s.way == DodgeWay::Left);
            }
            s.pressed = 0.0;
        } else {
            s.pressed -= seconds;
        }
    }
    if (const double way = s.dodge.step(seconds, data()); way > 0.0) {
        const double turned = s.way == DodgeWay::Back ? 0.0 : (s.way == DodgeWay::Left ? 0.5 : -0.5);
        const double facing = harry.rotation.y * std::numbers::pi / 2048.0 + turned * std::numbers::pi;
        sh::game::add_outside_push(static_cast<std::int32_t>(std::lround(-way * 4096.0 * std::sin(facing))),
                                   static_cast<std::int32_t>(std::lround(-way * 4096.0 * std::cos(facing))));
    }
}

bool dodging() { return state().dodge.safe(data()); }

void blow_landed(Blow blow) {
    if (sh::config::settings().hitFeel != 0) state().feel.land(data().blows[static_cast<std::size_t>(blow)]);
}

int push_percent(Blow blow) {
    return sh::config::settings().hitFeel != 0 ? data().blows[static_cast<std::size_t>(blow)].push_percent : 0;
}

int step_clock(std::int32_t delta, int updates) {
    State& s = state();
    if (!in_play()) {
        s.feel.stop();
        s.wheel = false;
        return 100;
    }
    s.feel.step(delta * updates / 4096.0);
    // The partners' world runs on: a clock slowed here alone would fall behind theirs.
    if (shared_game()) return 100;
    return s.wheel ? data().wheel_slow_percent : s.feel.clock_percent();
}

std::array<int, 2> picture_shake() { return state().feel.shake(); }

void slow_for_wheel(bool open) { state().wheel = open; }

std::uint32_t wheel_pad_hold_ms() { return static_cast<std::uint32_t>(std::lround(data().wheel_pad_hold_s * 1000.0)); }

std::int32_t pursuit_frames() { return static_cast<std::int32_t>(std::lround(data().pursuit_s * 60.0)); }

std::int32_t harry_body_scale() {
    if (sh::hooks::staged_cutscene()) return 4096;
    return static_cast<std::int32_t>(std::lround(sh::config::settings().harrySize * 40.96f));
}

int gun_reach_times() { return sh::config::settings().gunReach != 0 ? data().gun_reach_times : 1; }

int sight_percent() { return sneaking() ? data().sight_percent : 100; }
int noise_percent() { return sneaking() ? data().noise_percent : 100; }

}  // namespace sh::play
