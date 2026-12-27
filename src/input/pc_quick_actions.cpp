// SPDX-License-Identifier: GPL-3.0-or-later
//
// The PC action binds outside the PS1 pad mapping: keyboard keys and physical controller buttons resolved from the
// control scheme, sampled once per frame (frame-stable edges), and handed to the engine's quick actions.
#include "input/pc_quick_actions.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "engine/config/pc_config.h"
#include "engine/entities/game/modern_play_host.h"
#include "engine/game_state/game_state.h"
#include "engine/input/frame_edge.h"
#include "engine/items/quick_actions.h"
#include "input/pad.h"
#include "input/bind/double_tap.h"
#include "input/bind/long_press.h"
#include "input/bind/pad_chord.h"
#include "input/camera_style.h"
#include "input/touch/touch_controls.h"
#include "ui/hud/weapon_wheel.h"

extern "C" {
extern const unsigned char* g_sdlKeyboardState;
extern int g_thirdPersonCameraOn;
extern int g_PcDebugMenuActive;
int ShConsole_IsOpen(void);
}

int g_quickTurnRequested = 0;
int g_rearLookOn = 0;
int g_quickWeaponsOn = 0;

namespace {

// Frame identity for the edge caches. Not the vblank count: that is a per-frame delta, constant at a steady frame
// rate, which would freeze a cached edge (stuck reloads or dead binds).
std::int32_t s_inputFrame = 0;

sh::input::FrameEdgeCache& key_edges() {
    static sh::input::FrameEdgeCache cache;
    return cache;
}

sh::input::FrameEdgeCache& pad_edges() {
    static sh::input::FrameEdgeCache cache;
    return cache;
}

// Rising edge of a keyboard scancode, the same for every caller within a frame (a press that opens a screen must
// not count again when that screen first asks).
bool key_clicked(SDL_Scancode key) {
    if (key == SDL_SCANCODE_UNKNOWN || g_sdlKeyboardState == nullptr) {
        return false;
    }
    return key_edges().edge(key, g_sdlKeyboardState[key] != 0 && !sh::input::keyboard_taken(), s_inputFrame);
}

bool pad_clicked(int button) {
    if (button < 0) {
        return false;
    }
    return pad_edges().edge(button, sh::input::controller_bind_held(button), s_inputFrame);
}

// The binds of one control scheme (0 classic, 1 alternate cameras), resolved again when the binds change. The
// controller's go through one resolver, so a combination ("leftshoulder+rightshoulder") keeps its buttons' own
// binds quiet.
enum PadSlot : std::size_t {
    kPadReload,
    kPadCycle,
    kPadHeal,
    kPadQuickTurn,
    kPadFlashlight,
    kPadRearLook,
    kPadDodge,
    kPadWheel,
    kPadSlots
};

struct Binds {
    SDL_Scancode reload = SDL_SCANCODE_UNKNOWN, reload2 = SDL_SCANCODE_UNKNOWN, cycle = SDL_SCANCODE_UNKNOWN,
                 heal = SDL_SCANCODE_UNKNOWN, quick_turn = SDL_SCANCODE_UNKNOWN, flashlight = SDL_SCANCODE_UNKNOWN,
                 rear_look = SDL_SCANCODE_UNKNOWN, dodge = SDL_SCANCODE_UNKNOWN, wheel = SDL_SCANCODE_UNKNOWN;
    bool takes_dpad = false;  // a direction of the d-pad alone is a bind
    // Binds that are a shoulder button alone wait for the second press that makes it a dodge: 0 left, 1 right, -1.
    int reload_shoulder = -1, turn_shoulder = -1;
    sh::input::ChordResolver pad;
};

// The shoulder buttons pressed twice: Harry hops to that side.
sh::input::DoubleTap (&shoulders())[2] {
    static sh::input::DoubleTap s_taps[2];
    return s_taps;
}

int shoulder_of(const sh::input::PadBind& p) {
    if (p.count != 1) return -1;
    if (p.buttons[0] == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) return 0;
    return p.buttons[0] == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ? 1 : -1;
}

Binds& binds(int scheme) {
    static Binds s_binds[2];
    static int s_gen = -1;
    if (s_gen != g_bindsGeneration) {
        s_gen = g_bindsGeneration;
        const ControlScheme* sc[2] = {&sh::config::settings().classic, &sh::config::settings().altcam};
        const auto lookup = [](const std::string& name) {
            return sh::input::lookup_controller_bind(name.c_str(), SDL_GAMEPAD_BUTTON_INVALID);
        };
        for (int i = 0; i < 2; ++i) {
            Binds& b = s_binds[i];
            b.reload = SDL_GetScancodeFromName(sc[i]->keyReload);
            b.reload2 = SDL_GetScancodeFromName(sc[i]->keyReload2);
            b.cycle = SDL_GetScancodeFromName(sc[i]->keyCycleWeapons);
            b.heal = SDL_GetScancodeFromName(sc[i]->keyQuickHeal);
            b.quick_turn = SDL_GetScancodeFromName(sc[i]->keyQuickTurn);
            b.flashlight = SDL_GetScancodeFromName(sc[i]->keyFlashlight);
            b.rear_look = SDL_GetScancodeFromName(sc[i]->keyRearLook);
            b.dodge = SDL_GetScancodeFromName(sc[i]->keyDodge);
            b.wheel = SDL_GetScancodeFromName(sc[i]->keyWeaponWheel);
            std::vector<sh::input::PadBind> pad(kPadSlots);
            pad[kPadReload] = sh::input::parse_pad_bind(sc[i]->padReload, lookup);
            pad[kPadCycle] = sh::input::parse_pad_bind(sc[i]->padCycleWeapons, lookup);
            pad[kPadHeal] = sh::input::parse_pad_bind(sc[i]->padQuickHeal, lookup);
            pad[kPadQuickTurn] = sh::input::parse_pad_bind(sc[i]->padQuickTurn, lookup);
            pad[kPadFlashlight] = sh::input::parse_pad_bind(sc[i]->padFlashlight, lookup);
            pad[kPadRearLook] = sh::input::parse_pad_bind(sc[i]->padRearLook, lookup);
            pad[kPadDodge] = sh::input::parse_pad_bind(sc[i]->padDodge, lookup);
            pad[kPadWheel] = sh::input::parse_pad_bind(sc[i]->padWeaponWheel, lookup);
            b.takes_dpad = std::any_of(pad.begin(), pad.end(), [](const sh::input::PadBind& p) {
                return p.count == 1 && p.buttons[0] >= SDL_GAMEPAD_BUTTON_DPAD_UP &&
                       p.buttons[0] <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
            });
            b.reload_shoulder = shoulder_of(pad[kPadReload]);
            b.turn_shoulder = shoulder_of(pad[kPadQuickTurn]);
            b.pad.set_binds(std::move(pad));
        }
    }
    return s_binds[scheme];
}

// Steps the controller binds of the scheme in use once a frame; the other scheme forgets what it saw held.
void step_pad_binds(int scheme) {
    static int s_scheme = -1;
    Binds& b = binds(scheme);
    if (scheme != s_scheme) {
        b.pad.reset();
        s_scheme = scheme;
    }
    b.pad.step(static_cast<std::uint32_t>(SDL_GetTicks()),
               [](int bind) { return sh::input::controller_bind_held(bind); });
    const std::uint32_t now = static_cast<std::uint32_t>(SDL_GetTicks());
    const bool left = sh::input::controller_bind_held(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    const bool right = sh::input::controller_bind_held(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    shoulders()[0].step(now, left);
    shoulders()[1].step(now, right);
    if (left && right) {  // both together turn him round
        for (sh::input::DoubleTap& t : shoulders()) t.hold_off();
    }
}

// The wheel through an event watch: it still reports while the window grabs the mouse.
SDL_AtomicInt s_wheel = {0};

bool SDLCALL wheel_watch(void*, SDL_Event* event) {
    if (event->type != SDL_EVENT_MOUSE_WHEEL) {
        return true;
    }
    int delta = event->wheel.integer_y;
    if (event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
        delta = -delta;
    }
    if (delta != 0) {
        SDL_AddAtomicInt(&s_wheel, delta);
    }
    return true;
}

// Number keys 1..0 and '-' (kQuickWeaponOrder), their own previous state; the last one pressed this frame wins.
int weapon_key_pressed() {
    static const SDL_Scancode kKeys[sh::items::kQuickWeaponCount] = {
        SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_5,    SDL_SCANCODE_6,
        SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9, SDL_SCANCODE_0, SDL_SCANCODE_MINUS};
    static bool s_prev[sh::items::kQuickWeaponCount];
    const bool* keyboard = SDL_GetKeyboardState(nullptr);
    int target = -1;
    for (int i = 0; i < sh::items::kQuickWeaponCount; ++i) {
        const bool down = keyboard != nullptr && keyboard[kKeys[i]] && !sh::input::keyboard_taken();
        if (down && !s_prev[i]) {
            target = i;
        }
        s_prev[i] = down;
    }
    return target;
}

bool key_held(SDL_Scancode key) {
    return key != SDL_SCANCODE_UNKNOWN && g_sdlKeyboardState != nullptr && g_sdlKeyboardState[key] != 0 &&
           !sh::input::keyboard_taken();
}

bool in_gameplay() {
    namespace gs = sh::game_state;
    return gs::game_state() == gs::GameState::InGame && gs::sys_state() == gs::SysState::Gameplay;
}

}  // namespace

namespace sh::items {

QuickActions& quick_actions() {
    static QuickActions s_actions;
    return s_actions;
}

}  // namespace sh::items

unsigned int PC_RawControllerButtonClicked(int sdlButton) { return pad_clicked(sdlButton) ? 1u : 0u; }

int Pc_ReloadRequestGet(void) { return sh::items::quick_actions().reload_requested() ? 1 : 0; }

void Pc_ReloadRequestSet(int onOff) { sh::items::quick_actions().set_reload_requested(onOff != 0); }

// Off, the reload button is the only way to reload; a touchscreen has none, so it keeps the dry-fire reload.
int ShWeapons_AutoReloadOn(void) {
    if (ShTouch_Active()) {
        return 1;
    }
    return sh::config::settings().autoReload != 0;
}

int Pc_EquipOwnedWeapon(int invItemId) {
    return sh::items::quick_actions().equip_owned(invItemId, sh::items::game_quick_actions_host()) ? 1 : 0;
}

void ShActions_UpdateExtra(void) {
    static bool s_watch = false;
    ++s_inputFrame;
    const int scheme = g_thirdPersonCameraOn ? 1 : 0;
    step_pad_binds(scheme);
    const Binds& b = binds(scheme);

    // The controller's binds are stepped every frame above whatever the keys do: a stale previous state there
    // produced phantom reloads on aim entry.
    const bool dodges = sh::config::settings().dodge != 0;
    sh::items::QuickActionPresses p;
    p.cycle_weapons = key_clicked(b.cycle) || b.pad.clicked(kPadCycle);
    p.quick_heal = key_clicked(b.heal) || b.pad.clicked(kPadHeal);
    p.quick_turn = key_clicked(b.quick_turn) ||
                   (dodges && b.turn_shoulder >= 0 ? shoulders()[b.turn_shoulder].tapped()
                                                   : b.pad.clicked(kPadQuickTurn));
    p.flashlight = key_clicked(b.flashlight) || b.pad.clicked(kPadFlashlight);
    const bool reload_key = key_clicked(b.reload), reload_key2 = key_clicked(b.reload2),
               reload_pad = dodges && b.reload_shoulder >= 0 ? shoulders()[b.reload_shoulder].once()
                                                             : b.pad.clicked(kPadReload);
    p.reload = reload_key || reload_key2 || reload_pad;

    if (!s_watch) {
        SDL_AddEventWatch(wheel_watch, nullptr);
        s_watch = true;
    }
    // Taken even while a menu is open, so a turn of the wheel there does not switch later.
    p.wheel = SDL_SetAtomicInt(&s_wheel, 0);
    p.weapon_key = weapon_key_pressed();
    if (key_clicked(b.dodge) || b.pad.clicked(kPadDodge)) {
        sh::play::request_dodge(sh::play::DodgeWay::Back);
    }
    if (shoulders()[0].twice()) sh::play::request_dodge(sh::play::DodgeWay::Left);
    if (shoulders()[1].twice()) sh::play::request_dodge(sh::play::DodgeWay::Right);
    // The key opens the wheel at once; the controller's button, the left stick's click, only when held for a while.
    static sh::input::LongPress s_pad_wheel;
    const bool pad_wheel = s_pad_wheel.step(static_cast<std::uint32_t>(SDL_GetTicks()), b.pad.held(kPadWheel),
                                            sh::play::wheel_pad_hold_ms());
    sh::ui::weapon_wheel_update(key_held(b.wheel) || pad_wheel, p.wheel);
    if (sh::ui::weapon_wheel_open()) {
        p.wheel = 0;
    }

    sh::items::quick_actions().frame(p, sh::items::game_quick_actions_host());
}

bool ShActions_TakeDpad(void) {
    return g_thirdPersonCameraOn != 0 && binds(1).takes_dpad;
}

void ShRearLook_Update(void) {
    const int scheme = g_thirdPersonCameraOn ? 1 : 0;
    const Binds& b = binds(scheme);
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const bool held =
        (keys != nullptr && b.rear_look != SDL_SCANCODE_UNKNOWN && keys[b.rear_look] && !sh::input::keyboard_taken()) ||
        b.pad.held(kPadRearLook);
    // TPS only (not first person, not classic), gameplay only; cleared otherwise so it never latches.
    g_rearLookOn = (held && g_thirdPersonCameraOn && !sh::input::camera_styles().first_person() && in_gameplay() &&
                    !ShConsole_IsOpen() && !g_PcDebugMenuActive)
                       ? 1
                       : 0;
}
