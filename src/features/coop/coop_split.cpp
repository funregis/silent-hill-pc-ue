// SPDX-License-Identifier: GPL-3.0-or-later
#include "features/coop/coop_split.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "engine/app/partner_process.h"
#include "engine/audio/engine.h"
#include "engine/config/pc_config.h"
#include "engine/game_state/game_state.h"
#include "engine/log/sh_log.h"
#include "engine/platform/window.h"
#include "features/coop/coop_data.h"
#include "features/coop/coop_master.h"
#include "features/coop/coop_session.h"
#include "i18n/localization.h"
#include "input/pad.h"
#include "media/fmv/movie_player.h"
#include "net/crypto/room_key.h"
#include "net/session/net_session.h"
#include "render/scene/scene.h"

namespace sh::features::coop {

namespace gs = sh::game_state;
namespace net = sh::net;
namespace split = sh::coop::split;

namespace {

constexpr const char* kThisMachine = "127.0.0.1";
// How long the second game may take from its start to the room (a cold disk, a mod folder to read).
constexpr std::uint64_t kStartMs = 120000;
constexpr std::uint64_t kLayoutLookMs = 1000;

struct State {
    split::Role role = split::Role::None;
    split::Layout layout = split::Layout::SideBySide;
    split::Area screen;
    std::uint64_t since_ms = 0;
    bool begun = false;           // (first) the game was started
    bool joined = false;          // (second) it asked for the room
    split::PartnerStart start;    // (second)
    std::uint64_t looked_ms = 0;  // (second) when config.cfg was last read for the layout
};

State& st() {
    static State s;
    return s;
}

std::uint64_t now_ms() { return SDL_GetTicks(); }

sh::platform::WindowArea window_half(int player) {
    const split::Area a = split::half_of(st().screen, st().layout, player);
    return {a.x, a.y, a.w, a.h};
}

// Two games keep their maps' pictures in one video memory: each takes a part that leaves room for the rest of both, and
// large pictures are scaled down. Full, the driver moves textures out and back, which stops both games again and again.
void set_texture_cache(bool shared) {
    const sh::config::Settings& c = sh::config::settings();
    const std::size_t bytes = static_cast<std::size_t>(std::max(0, c.textureCacheMb)) << 20;
    sh::scene::set_texture_cache(shared ? bytes / 3 : bytes,
                                 static_cast<std::uint32_t>(std::max(2, c.textureCacheMaps)));
    sh::scene::set_texture_side(shared ? c.splitTextureSize : 0);
    sh::scene::share_video_memory(shared);
}

void take_half(int player) {
    sh::platform::set_window_area(window_half(player));
    SH_LOG_INFO(GAME, "[SPLIT] player %d's half: %s of the screen, %dx%d", player + 1,
                st().layout == split::Layout::Stacked ? "one above the other" : "side by side", window_half(player).w,
                window_half(player).h);
}

// (First) One player again: the whole window, every pad and the whole texture cache.
void end_split() {
    State& s = st();
    if (s.role != split::Role::First) return;
    s = State{};
    sh::platform::clear_window_area();
    const sh::config::Settings& c = sh::config::settings();
    sh::platform::apply_window_mode(c.windowWidth, c.windowHeight, sh::platform::window_mode_from_config(c.fullscreen));
    sh::input::share_pads(-1);
    set_texture_cache(false);
    SH_LOG_INFO(GAME, "[SPLIT] the split screen is over");
}

}  // namespace

split::Role split_role() { return st().role; }

bool split_start_second(const std::string& text) {
    const std::optional<split::PartnerStart> start = split::partner_start_from_text(text);
    if (!start) return false;
    State& s = st();
    s.role = split::Role::Second;
    s.start = *start;
    s.screen = start->screen;
    s.since_ms = now_ms();
    // The config is the first game's: what follows is this run's alone.
    sh::config::keep_file_unchanged();
    sh::config::Settings& c = sh::config::settings();
    s.layout = split::layout_from_config(c.splitScreen);
    const sh::platform::WindowArea half = window_half(1);
    c.windowWidth = half.w;
    c.windowHeight = half.h;
    c.fullscreen = 0;
    c.quickSetup = 0;
    c.skipIntros = std::max(c.skipIntros, 1);
    c.checkUpdates = 0;
    c.showConsole = 0;
    c.coopVoice = 0;
    c.textureCacheMb /= 3;
    sh::scene::set_texture_side(c.splitTextureSize);
    sh::scene::share_video_memory(true);
    // Another player than the first game's: the host keeps his things and his place by this id.
    std::snprintf(c.coopPlayerId, sizeof c.coopPlayerId, "%s", net::room::new_password_salt().c_str());
    sh::platform::start_in_window_area(half);
    sh::input::share_pads(1, &split::pad_player);
    return true;
}

std::string Session::split_screen() const {
    if (st().role == split::Role::None) return {};
    return playing() ? "on" : "starting";
}

Result<void> Session::start_split(const sh::coop::HostOptions& o) {
    if (active()) return Result<void>::fail("a session is open: leave it first");
    if (st().role != split::Role::None) return Result<void>::fail("a split screen is open");
    if (!net::transport_available()) return Result<void>::fail("this build has no multiplayer network");
    if (gs::game_state() != gs::GameState::MainMenu) return Result<void>::fail("a game is hosted from the title");
    const sh::platform::WindowArea display = sh::platform::display_area();
    if (display.w < 2 || display.h < 2) return Result<void>::fail("the display's size is unknown");
    reload_rules();
    stop_browsing();
    State& s = st();
    s = State{};
    s.role = split::Role::First;
    s.layout = split::layout_from_config(sh::config::settings().splitScreen);
    s.screen = {display.x, display.y, display.w, display.h};
    s.since_ms = now_ms();

    // A room nobody else can reach: its port answers on this machine only and no list names it.
    std::uint16_t bound = 0;
    std::unique_ptr<net::RouteSource> source = net::direct_route_source(0, &bound, kThisMachine);
    if (!source) {
        s = State{};
        return Result<void>::fail("no free port on this machine");
    }
    port_ = 0;
    master_.reset();
    code_.clear();
    become_direct();
    room_name_.clear();
    requested_max_ = 2;
    relay_.clear();
    story_ = o.story;
    difficulty_ = std::clamp(o.difficulty, -1, 1);
    host_save_ = o.save;
    friendly_fire_percent_ = rules().friendly_fire_percent;
    monster_health_percent_ = rules().monster_health_percent;
    revive_health_percent_ = rules().revive_health_percent;
    if (const Result<void> opened = open_host(std::move(source), "direct", false); !opened) {
        s = State{};
        return opened;
    }
    const split::PartnerStart start{bound, code_, s.screen, sh::platform::system_window()};
    if (const Result<void> started = sh::app::start_partner_game(split::to_text(start)); !started) {
        s = State{};
        leave();
        return started;
    }
    SH_LOG_INFO(GAME, "[SPLIT] the second player's game starts (port %d of this machine)", bound);
    take_half(0);
    sh::input::share_pads(0, &split::pad_player);
    set_texture_cache(true);
    return Result<void>::ok();
}

// Each frame of both games, session or not.
void Session::split_frame() {
    State& s = st();
    if (s.role == split::Role::None) return;
    const std::uint64_t now = now_ms();
    if (s.role == split::Role::First) {
        if (active() && !s.begun) {
            const auto second = partners_.find(1);
            if (phase_ == Phase::Hosting && second != partners_.end() && second->second.ready) {
                s.begun = true;
                const Result<void> r = host_save_.empty() ? start() : start_save(std::string(host_save_));
                if (!r) fail("ui.coop.error.start", r.error());
            } else if (!sh::app::partner_game_running() || now - s.since_ms > kStartMs) {
                fail("ui.coop.split.failed", "");
            }
        }
        // The first game goes on alone when the second player left it.
        if (!active() || (s.begun && partners_.empty())) {
            end_split();
            return;
        }
        if (const split::Layout chosen = split::layout_from_config(sh::config::settings().splitScreen);
            chosen != s.layout) {
            s.layout = chosen;
            take_half(0);
        }
        sh::platform::set_window_on_top(sh::platform::window_focused());
        return;
    }

    // The second game lives as long as its session, and never longer than the first one's window.
    if ((s.joined && !active()) || (!s.joined && now - s.since_ms > kStartMs) ||
        !sh::platform::system_window_exists(s.start.window)) {
        SH_LOG_INFO(GAME, "[SPLIT] the first game's session is over: this one ends");
        sh::platform::exit_game();
    }
    if (!s.joined && gs::game_state() == gs::GameState::MainMenu) {
        reload_rules();
        if (const sh::coop::Playable* own = rules().playable(rules().split_screen_character)) {
            std::snprintf(sh::config::settings().coopPlayerName, sizeof sh::config::settings().coopPlayerName, "%s",
                          sh::i18n::ui_text(own->label.c_str()));
        }
        s.joined = true;
        const std::string target = std::string(kThisMachine) + ":" + std::to_string(s.start.port) + " " + s.start.code;
        if (const Result<void> r = join(target); !r) {
            SH_LOG_ERROR(GAME, "[SPLIT] the first game's room does not open: %s", r.error().c_str());
            return;
        }
    }
    if (phase_ == Phase::Lobby && !ready_) (void)set_ready(true);
    if (now - s.looked_ms > kLayoutLookMs) {
        // The first game writes the choice of its Options into the file both read.
        s.looked_ms = now;
        char value[16] = {};
        if (sh::config::read_value("split_screen", value, sizeof value)) {
            if (const split::Layout chosen = split::layout_from_config(std::atoi(value)); chosen != s.layout) {
                s.layout = chosen;
                take_half(1);
            }
        }
    }
    sh::platform::set_window_on_top(sh::platform::system_window_in_front(s.start.window));
    // The first game plays the music, the lines and the movies for both.
    double apart_m = 0.0;
    bool same_map = true;
    if (const auto first = partners_.find(0); playing() && first != partners_.end() && first->second.body.known()) {
        const auto me = gs::chara_position(0);
        const auto& other = first->second.body.newest();
        same_map = first->second.map == local_map();
        apart_m = std::hypot(static_cast<double>(me.x) - other.x, static_cast<double>(me.z) - other.z) / 4096.0;
    }
    sh::audio::audio_engine().set_shared_gains(0.0f, split::second_game_effects(apart_m, same_map));
    sh::fmv::movie_sound().volume = 0.0f;
}

}  // namespace sh::features::coop
