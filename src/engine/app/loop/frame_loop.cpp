// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's frame loop services (frame_loop.h): the console timing of the game and its answers to the loop
// classes' questions (who is in control, is a scene playing, is the game held by an overlay) read from the session.

#include "engine/devtools/free_camera_api.h"
#include "engine/app/loop/frame_loop.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_timer.h>

#include "audio/voice/voice_line_player.h"
#include "engine/app/pc_paths.h"
#include "engine/config/pc_config.h"
#include "engine/coop/comms_link.h"
#include "engine/coop/coop_link.h"
#include "engine/entities/game/modern_play_host.h"
#include "engine/game_state/game_state.h"
#include "engine/game_state/session.h"
#include "engine/app/gameflow/demo_host.h"
#include "engine/gameflow/flow_data.h"
#include "engine/gameflow/soft_reset.h"
#include "engine/log/sh_log.h"
#include "engine/loop/frame_clock.h"
#include "engine/loop/frame_pacer.h"
#include "engine/loop/frame_view.h"
#include "engine/loop/input_gate.h"
#include "engine/loop/pad_tracker.h"
#include "engine/loop/reset_watch.h"
#include "engine/loop/vblank_clock.h"
#include "engine/screens/screens_view.h"
#include "engine/timing/line_counter.h"
#include "engine/timing/vblank.h"
#include "input/sdl_pad.h"
#include "render/gpu/render_state.h"
#include "engine/mods/data_reload.h"
#include "engine/devtools/tool_mode.h"
#include "input/mouse_pointer.h"

extern "C" {
const char* ShGameData_Path(void);
void Pc_DebugMenu_Close(void);
extern int g_turboOn;
extern int g_frameRateUnlocked;
extern int g_freeCameraOn;
extern int g_movieClockDiscard;
extern int g_consoleTyping;
extern int g_consoleHoldsInput;
extern int g_PcDebugMenuActive;
extern const unsigned char* g_sdlKeyboardState;
}

namespace sh::loop {
namespace {

namespace gs = sh::game_state;
using sh::game::session;

constexpr int kVBlanksPerSecond = 60;
constexpr int kFadeNone = 1;  // the fade's idle status

int game_state() { return session().game.game_state; }
int sys_state() { return session().system.flow.sys_state; }
bool state_is(gs::GameState s) { return game_state() == static_cast<int>(s); }
bool sys_is(gs::SysState s) { return sys_state() == static_cast<int>(s); }

// --- frame clock ---

// The console the game was written for: an NTSC line rate, a 60 Hz frame, the game's tuning of the slowest frame
// (15 fps), the longest step (30 fps) and gravity.
ClockSpec game_clock_spec() {
    ClockSpec spec;
    spec.lines_per_second = 15780;
    spec.vblanks_per_second = kVBlanksPerSecond;
    spec.slowest_frame_rate = kVBlanksPerSecond / 4;
    spec.step_frame_rate = kVBlanksPerSecond / 2;
    spec.gravity = 9.8f;
    spec.max_vblanks_in_control = 4;
    spec.max_vblanks_otherwise = 16;
    spec.scene_debt_limit = 2 * 4096;
    return spec;
}

FrameClock& clock() {
    static FrameClock c(game_clock_spec());
    return c;
}

class EmulatedLineCounter final : public LineCounter {
public:
    int read() override { return sh::timing::line_count(); }
};

// A cutscene runs or the letterbox bars are anywhere but at rest.
bool scene_playing() {
    return session().sys_flag(sh::game::sys_flag::kCutscene) ||
           session().system.flow.cutscene_border != sh::game::kCutsceneBorderNone;
}

bool player_in_control() { return state_is(gs::GameState::InGame) && sys_is(gs::SysState::Gameplay); }

// The console, the debug menu or the editor hold the game, unless a pause or a map message already holds it. A
// multiplayer game's world is shared: nothing of this player's stops it.
bool held_by_overlay() {
    if (const auto world_held = sh::coop::link().world_held; world_held != nullptr && world_held()) return true;
    if (const auto keep_running = sh::coop::link().keep_world_running; keep_running != nullptr && keep_running()) {
        return false;
    }
    const sh::devtools::ToolMode& tool = sh::devtools::tool_mode();
    return (g_consoleTyping || g_PcDebugMenuActive || (tool.active && tool.run_frames == 0)) &&
           !session().music_status(sh::game::music_status::kPause) && !session().system.flow.message_shown;
}

FrameStep s_step;
ButtonLatch s_button_latch;
// The frame was paced by the timer or not at all: it may come before the next vertical blank.
bool s_free_rate = false;
// Vertical blanks one frame takes at the chosen rate (0: this frame is not one of the capped ones), and the updates
// still to run, without a present, to make up a frame that took longer.
int s_usual_vblanks = 0;
int s_updates_owed = 0;
// A demo's recorded frame lasts several vertical blanks. When frames come faster than that, the ones before the
// next recorded frame is due only present (the scene blended between the last two updates, as in play above the
// blank rate); the updates, their steps and their recorded input stay those of the recording.
bool s_demo_between = false;  // frames come faster than the demo's updates
bool s_demo_waits = false;    // the coming frame only presents
int s_demo_blanks = 0;        // vertical blanks since the update on screen was due
// The longest stall made up, in vertical blanks.
constexpr int kMadeUpVBlanks = 8;

void commit_step(const FrameStep& step) {
    frame_delta() = step.delta;
    frame_delta_raw() = step.delta_raw;
    frame_gravity() = step.gravity;
}

// --- frame pacer ---

class PlatformPacerHost final : public PacerHost {
public:
    int vblank_count() override { return sh::timing::vblank_count(); }
    void wait_vblank() override { sh::timing::wait_vblank(); }
    std::uint64_t ticks_ms() override { return SDL_GetTicks(); }
    std::uint64_t perf_counter() override { return SDL_GetPerformanceCounter(); }
    std::uint64_t perf_frequency() override { return SDL_GetPerformanceFrequency(); }
    void sleep_ms(std::uint32_t ms) override { SDL_Delay(ms); }
};

// A phone presents FIFO on a display asked to run at the frame cap (engine/platform/display_rate.h).
bool display_paces_frames() {
#ifdef __ANDROID__
    return sh::config::settings().vsync != 0;
#else
    return false;
#endif
}

FramePacer& pacer() {
    static FramePacer p(PacerSpec{kVBlanksPerSecond, 50});
    return p;
}

// Screens with nothing running under them (no animation stepping, no world): they may follow the player's frame
// rate cap instead of one vertical blank a frame. The inventory spins live item models on gameplay timing and is
// left out; cursor puzzles scale their cursor by the step.
bool screen_unlocked() {
    if (!sh::config::settings().menuFpsUnlock) {
        return false;
    }
    if (state_is(gs::GameState::MainMenu) || state_is(gs::GameState::OptionScreen) ||
        state_is(gs::GameState::PaperMapScreen)) {
        return true;
    }
    if (state_is(gs::GameState::InGame) && (sys_is(gs::SysState::OptionsMenu) || sys_is(gs::SysState::MapScreen))) {
        return true;
    }
    return sh::input::mouse_pointer().puzzle_active();
}

// --- profiler ---

FrameProfiler s_profiler;

std::uint32_t now_ms() { return static_cast<std::uint32_t>(SDL_GetTicks()); }

// --- soft reset ---

const sh::gameflow::SoftResetRules& reset_rules() {
    static sh::gameflow::SoftResetRules r;
    static std::uint32_t r_epoch = sh::mods::kNeverRead;
    if (sh::mods::data_stale(r_epoch)) {
        r = [] {
            char mods[1024];
            PcPaths_ExeFile(mods, sizeof(mods), "mods");
            std::string err;
            sh::gameflow::SoftResetRules loaded = sh::gameflow::load_config<sh::gameflow::SoftResetRules>(
                ShGameData_Path(), mods, "soft_reset.json", &err);
            if (!err.empty()) {
                SH_ERR("[WARMRESET] config/soft_reset.json: %s (built-in rules)", err.c_str());
            }
            return loaded;
        }();
    }
    return r;
}

const ResetWatch& reset_watch() {
    static const ResetWatch w(reset_rules().spec);
    return w;
}

const VBlankTimers& vblank_timers() {
    static const VBlankTimers t = [] {
        VBlankTimers v;
        v.add(&demo_vblanks());
        v.add(&reset_hold_vblanks());
        for (std::int32_t& c : session().system.flow.frame_counters) {
            v.add(&c);
        }
        return v;
    }();
    return t;
}

// --- pads ---

constexpr std::uint32_t kButtonStart = 1u << 3;

PadSpec game_pad_spec() {
    PadSpec spec;
    spec.dpad = {1u << 4, 1u << 5, 1u << 6, 1u << 7};
    spec.left_analog = {1u << 16, 1u << 17, 1u << 18, 1u << 19};
    spec.right_analog = {1u << 20, 1u << 21, 1u << 22, 1u << 23};
    spec.direction = {1u << 24, 1u << 25, 1u << 26, 1u << 27};
    spec.dead_zone = gs::pad::kStickThreshold;
    spec.repeat_delay = kVBlanksPerSecond / 2;
    spec.repeat_interval = kVBlanksPerSecond / 20;
    spec.dpad_stick = 45;
    spec.dpad_steer = 32;
    spec.dpad_steer_back_walk = -32;
    spec.dpad_steer_back_run = -64;
    return spec;
}

const PadTracker& tracker() {
    static const PadTracker t(game_pad_spec());
    return t;
}

// The second byte of the report (type and length) marks a pad in analog mode.
PadInput input_of(const sh::game::RawPad& pad) {
    PadInput in;
    in.connected = pad.status != 0xFF;
    in.analog = (pad.kind & 0x53) == 0x53;
    in.buttons_up = pad.buttons;
    in.sticks = {pad.right_x, pad.right_y, pad.left_x, pad.left_y};
    return in;
}

std::array<std::int8_t, 4> axes(const sh::game::PadSticks& s) { return {s.right_x, s.right_y, s.left_x, s.left_y}; }

sh::game::PadSticks sticks_of(const std::array<std::int8_t, 4>& a) { return {a[0], a[1], a[2], a[3]}; }

PadState state_of(const sh::game::PadState& c) {
    PadState s;
    s.repeat_ticks = c.pulse_ticks;
    s.held = c.held;
    s.pressed = c.clicked;
    s.released = c.released;
    s.pulsed = c.pulsed;
    s.pulsed_menu = c.pulsed_menu;
    s.sticks_raw = axes(c.sticks);
    s.sticks = axes(c.sticks_past_dead_zone);
    s.steer = axes(c.steer);
    return s;
}

void write_back(sh::game::PadState& c, const PadState& s) {
    c.pulse_ticks = s.repeat_ticks;
    c.held = s.held;
    c.clicked = s.pressed;
    c.released = s.released;
    c.pulsed = s.pulsed;
    c.pulsed_menu = s.pulsed_menu;
    c.sticks = sticks_of(s.sticks_raw);
    c.sticks_past_dead_zone = sticks_of(s.sticks);
    c.steer = sticks_of(s.steer);
}

}  // namespace

FpsChoice fps_choice(bool menu) {
    FpsChoice fps;
    fps.locked_refresh = (sh::config::settings().vsync != 0 && sh::config::settings().refreshRate > 0)
                             ? sh::config::settings().refreshRate
                             : 0;
    fps.uncapped = g_frameRateUnlocked || sh::config::settings().fpsCap == 0;
    fps.cap = sh::config::settings().fpsCap;
    fps.menu = menu;
    fps.display_paced = display_paces_frames();
    return fps;
}

// The vertical blanks a recorded frame of the demo stays on screen.
int demo_frame_blanks() {
    return std::max(sh::gameflow::demo_player().present_interval(), static_cast<int>(frame_interval_vblanks()));
}

void pace_demo_frame() {
    PlatformPacerHost host;
    sh::gameflow::demo_player().update_present_interval();
    const FpsChoice fps = fps_choice(false);
    const int target = pacer().target_fps(fps);
    // Only the demo's play itself: its loading screens keep their one frame a blank. The replay clock and
    // fast-forward run the recorded frames one after another.
    s_demo_between = state_is(gs::GameState::InGame) &&
                     (target <= 0 || target * demo_frame_blanks() > kVBlanksPerSecond) &&
                     !sh::timing::virtual_time::active() && !g_skipSwapInterval && !g_turboOn;
    s_free_rate = s_demo_between;
    s_usual_vblanks = 0;
    if (!s_demo_between) {
        s_demo_blanks = 0;
        frame_vblanks() =
            pacer().demo_frame(host, sh::gameflow::demo_player().present_interval(), frame_interval_vblanks());
        return;
    }
    s_demo_blanks += pacer().capped_frame(host, false, true, 0, fps);
    frame_vblanks() = s_demo_blanks;
}

void pace_frame() {
    PlatformPacerHost host;
    const bool unlocked = screen_unlocked();
    const FpsChoice fps = fps_choice(unlocked);
    const int target = pacer().target_fps(fps);
    // A map event's scene runs outside Gameplay. Above 60 it presents between its updates like gameplay; at or
    // below 60 it keeps the one-blank frame, so its updates do not change with the cap.
    const bool event_scene = state_is(gs::GameState::InGame) && sys_is(gs::SysState::EventCallback) &&
                             (target <= 0 || target > kVBlanksPerSecond) && !sh::timing::virtual_time::active();
    if (!sys_is(gs::SysState::Gameplay) && !unlocked && !event_scene) {
        frame_vblanks() = pacer().fixed_frame(host, g_turboOn != 0);
        s_free_rate = false;
        s_usual_vblanks = 0;
        return;
    }
    const bool apply_cap = state_is(gs::GameState::InGame) || unlocked;
    s_free_rate = apply_cap && (target <= 0 || target > kVBlanksPerSecond || kVBlanksPerSecond % target != 0);
    s_usual_vblanks = !apply_cap ? 0
                      : (target <= 0 || target >= kVBlanksPerSecond) ? 1
                      : (kVBlanksPerSecond + target - 1) / target;
    frame_vblanks() = pacer().capped_frame(host, sh::screens::fade_status() != kFadeNone, apply_cap,
                                           frame_interval_vblanks(), fps);
}

void clock_demo_frame() {
    const int interval = sh::gameflow::demo_player().present_interval();
    s_demo_waits = false;
    if (s_demo_between) {
        const int due = demo_frame_blanks();
        s_demo_waits = s_demo_blanks < due;
        if (s_demo_waits) {
            // No game time passes until the next recorded frame is due.
            frame_uncapped_vblanks() = 0;
            frame_vblanks() = interval;
            s_step = FrameStep{};
            return;
        }
        frame_vblanks() = s_demo_blanks;
        // A frame longer than the recorded one is not made up: the demo runs late, as it always did.
        s_demo_blanks = s_demo_blanks - due < due ? s_demo_blanks - due : 0;
    }
    frame_uncapped_vblanks() = frame_vblanks();
    frame_vblanks() = interval;
    s_step = clock().demo_step(interval, frame_uncapped_vblanks());
}

void clock_credit_vblanks() {
    frame_uncapped_vblanks() = frame_vblanks();
    frame_vblanks() = clock().credited_vblanks(frame_vblanks(), player_in_control());
}

void clock_line_frame() {
    EmulatedLineCounter counter;
    s_step = clock().line_step(counter);
}

void clock_commit() {
    const bool demo = session().sys_flag(sh::game::sys_flag::kDemo);
    const bool held = held_by_overlay();
    FrameStep step = s_step;
    // In play a frame that took longer than usual becomes several updates of the usual step (the first now, the
    // others before the next present). Replays run on the virtual clock, whose frames keep their recorded steps.
    s_updates_owed = 0;
    if (!demo && !held && s_usual_vblanks > 0 && player_in_control() && !scene_playing() &&
        !sh::timing::virtual_time::active() && !g_skipSwapInterval && !g_turboOn &&
        frame_uncapped_vblanks() > s_usual_vblanks) {
        const UpdatePlan plan = plan_updates(frame_uncapped_vblanks(), s_usual_vblanks, kMadeUpVBlanks);
        s_updates_owed = plan.updates - 1;
        frame_vblanks() = plan.vblanks;
        frame_uncapped_vblanks() = plan.vblanks;
        step = clock().demo_step(plan.vblanks, plan.vblanks);
    }
    commit_step(step);
    sh::timing::clear_line_count();

    if (!demo) {
        CatchUpInput in;
        in.wall_clock = sh::timing::wall_clock_q12();
        in.wall_clock_step = g_skipSwapInterval || g_turboOn;
        in.scene_playing = scene_playing();
        in.frozen = held;
        in.forget_debt = g_movieClockDiscard != 0;
        in.free_rate = frame_rate_free();
        g_movieClockDiscard = 0;
        // Voices hold with the game clock, or a line runs ahead of the held scene.
        sh::audio::voice_lines().hold(held);
        step = clock().catch_up(step, in);
    }

    if (held) {
        step = FrameStep{};
    } else if (!demo) {
        // The real time stays in delta_raw.
        const int percent = sh::play::step_clock(step.delta, 1 + s_updates_owed);
        step.delta = sh::play::slowed(step.delta, percent);
        step.gravity = sh::play::slowed(step.gravity, percent);
    }
    commit_step(step);
    FrameTiming& t = frame_timing();
    // The console's frame in play lasts the blanks the game asks for (2: 30 frames a second); the updates split it
    // only when the cap runs them faster. Scenes, menus and the replay clock run the console's own frames.
    const bool split = !demo && s_usual_vblanks > 0 && s_usual_vblanks < frame_interval_vblanks() &&
                       state_is(gs::GameState::InGame) && sys_is(gs::SysState::Gameplay) &&
                       !sh::timing::virtual_time::active();
    t.game_frame_vblanks = split ? frame_interval_vblanks() : 1;
    gate_tick30(t);
    // The virtual clock of a replay ticks a blank per frame: it has no frame between two blanks.
    t.render_only_next = demo ? (s_demo_waits ? 1 : 0)
                         : (s_free_rate && !held && step.delta == 0 && !sh::timing::virtual_time::active()) ? 1 : 0;
}

bool in_play() { return player_in_control(); }

bool update_owed() { return s_updates_owed > 0; }

void update_owed_done() {
    --s_updates_owed;
    // The next update of the same step: its own 30 Hz gate.
    FrameTiming& t = frame_timing();
    gate_tick30(t);
}

bool frame_rate_free() { return s_free_rate && !sh::timing::virtual_time::active(); }

void profile_mark(FrameMark mark) { s_profiler.mark(mark, now_ms()); }

void profile_sample() {
    const ProfileSample s = s_profiler.sample(now_ms(), frame_uncapped_vblanks());
    if (s.slow) {
        const auto& p = s.slow->phase_ms;
        SH_LOG_DEBUG(RENDER,
                     "slow frame: %u ms (present %u, tail %u, top %u, update %u, files %u, sync %u) in game state %d, "
                     "system state %d",
                     (unsigned)s.slow->total_ms, (unsigned)p[kPresent], (unsigned)p[kTail], (unsigned)p[kTopOfFrame],
                     (unsigned)p[kUpdate], (unsigned)p[kFiles], (unsigned)p[kSync], game_state(), sys_state());
    }
    if (s.window) {
        const ProfileWindow& w = *s.window;
        SH_LOG_DEBUG(RENDER, "frame time %.1f ms (%.1f fps), longest %lu ms, %.2f vertical blanks a frame, %lu frames",
                     w.average_ms, w.fps, (unsigned long)w.worst_ms, w.vblanks_per_frame, (unsigned long)w.frames);
        if (w.has_phases) {
            SH_LOG_DEBUG(RENDER,
                         "  of it present %.1f, tail %.1f, top %.1f, update %.1f, files %.1f, sync %.1f ms; map %d",
                         w.phase_ms[kPresent], w.phase_ms[kTail], w.phase_ms[kTopOfFrame], w.phase_ms[kUpdate],
                         w.phase_ms[kFiles], w.phase_ms[kSync], gs::save_active() ? gs::save_map_index() : -1);
        }
    }
}

void vblank_tick() { vblank_timers().tick(); }

void install_vblank_tick() {
    vblank_timers();
    static const bool stop_registered = [] {
        std::atexit([] { vblank_clock().stop(); });
        return true;
    }();
    (void)stop_registered;
    vblank_clock().set_callback(&vblank_tick);
}

bool warm_reset_due() {
    const sh::game::Session& s = session();
    ResetInput in;
    // Boot and the intro, and the frames in which a save is being read or written.
    in.blocked = reset_rules().blocked(s.game.game_state, s.game.game_steps[0]);
    in.demo_playing = s.sys_flag(sh::game::sys_flag::kDemo);
    in.at_main_menu = state_is(gs::GameState::MainMenu);
    in.requested = s.sys_flag(sh::game::sys_flag::kWarmReset);
    in.held = s.game.pads[0].held;
    in.pressed = s.game.pads[0].clicked;

    const char* cause = reset_watch().check(in, {&demo_vblanks(), &reset_hold_vblanks()});
    if (cause == nullptr) {
        return false;
    }
    // One line per reset: a reset nobody asked for drops the player to the title mid-game.
    SH_LOG_DEBUG(
        GAME,
        "back to the title (%s): buttons 0x%04X, hold timer %d, system flags 0x%X, game state %d, system state %d",
        cause, (unsigned int)(s.game.pads[0].held & 0xFFFF), (int)reset_hold_vblanks(),
        (unsigned int)s.system.process.sys_flags, game_state(), sys_state());
    return true;
}

void pad_init() {
    sh::input::PadSystem& pads = sh::input::PadSystem::instance();
    pads.attach(0, &session().game.raw_pad);
    pads.attach(1, &session().game.pads[1].raw);
    pads.enableUpdates();
}

void pad_read() {
    sh::game::RawPad& raw = session().game.pads[0].raw;
    raw = session().game.raw_pad;
    raw.buttons = s_button_latch.take(raw.buttons);
}

void pad_latch() {
    const sh::game::RawPad& raw = session().game.raw_pad;
    if (raw.status == 0) s_button_latch.seen(raw.buttons);
}

void pad_build() {
    const std::uint32_t run = session().game.settings.binds.run;
    for (int i = 0; i < 2; ++i) {
        sh::game::PadState& c = session().game.pads[i];
        PadState s = state_of(c);
        tracker().update(s, input_of(c.raw), frame_vblanks(), i == 0, run);
        write_back(c, s);
    }
}

void pad_update() {
    pad_read();
    pad_build();
}

void input_gate_after_pad() {
    sh::game::PadState& c = session().game.pads[0];
    // A demo replays recorded input, which would drive the menu's rows: it counts as not in game. The title keeps
    // the menu (Go to map). The menu reads the pad itself in its own tick, so the pad is not taken from the game here.
    if (g_PcDebugMenuActive && ((!state_is(gs::GameState::InGame) && !state_is(gs::GameState::MainMenu)) ||
                                session().sys_flag(sh::game::sys_flag::kDemo))) {
        Pc_DebugMenu_Close();
    }
    // A load (title, load screens, map load) ends the free camera; its own off path runs in game only.
    if (g_freeCameraOn && (state_is(gs::GameState::MainMenu) || state_is(gs::GameState::LoadSavegameScreen) ||
                           state_is(gs::GameState::MainLoadScreen) || state_is(gs::GameState::AutoLoadSavegame) ||
                           state_is(gs::GameState::LoadMapScreen))) {
        sh::devtools::set_free_camera(false);
    }
    if (g_freeCameraOn && !g_PcDebugMenuActive) {
        PadState s = state_of(c);
        InputGate::free_camera_take(s);
        write_back(c, s);
    }
    // A multiplayer session's pause menu or chat line: the world runs on, the player stands still. The buttons held
    // under it were cleared, so the pad took them all as new presses: they are not, neither for what is open nor for
    // the game on the frame it closed.
    static bool s_coop_took = false;
    static std::uint32_t s_coop_held = 0;
    const auto take_window = sh::coop::comms().take_window_input;
    if (const auto take = sh::coop::comms().take_input; take != nullptr || take_window != nullptr || s_coop_took) {
        if (s_coop_took) {
            c.clicked = c.held & ~s_coop_held;
            c.pulsed &= c.clicked;
            c.pulsed_menu &= c.clicked;
        }
        const std::uint32_t held = c.held;
        s_coop_took = (take_window != nullptr && take_window()) || (take != nullptr && take());
        if (s_coop_took) {
            s_coop_held = held;
            PadState s = state_of(c);
            InputGate::console_take(s, true, false, true, kButtonStart);
            write_back(c, s);
        }
    }
    // A world the session holds (a lost host) is not played meanwhile; the session's pause menu above still opens.
    if (const auto world_held = sh::coop::link().world_held; world_held != nullptr && world_held()) {
        PadState s = state_of(c);
        InputGate::console_take(s, true, false, true, kButtonStart);
        write_back(c, s);
    }
    if (g_consoleTyping || g_consoleHoldsInput) {
        const unsigned char* ks = g_sdlKeyboardState;
        const bool keys_down = ks == nullptr || ks[SDL_SCANCODE_RETURN] || ks[SDL_SCANCODE_GRAVE];
        PadState s = state_of(c);
        g_consoleHoldsInput =
            InputGate::console_take(s, g_consoleTyping != 0, g_consoleHoldsInput != 0, keys_down, kButtonStart) ? 1 : 0;
        write_back(c, s);
    }
}

}  // namespace sh::loop
