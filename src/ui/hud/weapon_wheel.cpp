// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/hud/weapon_wheel.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

#include "engine/config/pc_config.h"
#include "engine/debug/overlay/debug_overlay.h"
#include "engine/entities/game/modern_play_host.h"
#include "engine/ids/game_numbers.h"
#include "engine/input/wheel_pointer.h"
#include "engine/items/quick_actions.h"
#include "features/hud/overlay_text.h"
#include "i18n/localization.h"
#include "input/pad.h"
#include "render/overlay/overlay.h"

namespace sh::ui {

namespace {

namespace ov = sh::overlay;

constexpr double kMouseRadius = 110.0;  // counts of the mouse from the middle to the ring

struct Entry {
    int item = -1;
    bool heal = false;
    std::string name;
    std::string count;
};

struct Wheel {
    bool open = false;
    std::vector<Entry> entries;
    sh::input::WheelPointer pointer;
    int chosen = -1;
    int health = 0;
};

Wheel& wheel() {
    static Wheel w;
    return w;
}

std::atomic<float> s_mouse_x = 0.0f, s_mouse_y = 0.0f;

// Beside the camera's own reading of the mouse, which drains it.
bool SDLCALL mouse_watch(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_MOUSE_MOTION && wheel().open) {
        s_mouse_x += event->motion.xrel;
        s_mouse_y += event->motion.yrel;
    }
    return true;
}

std::string item_name(const std::string& item) {
    std::string name = sh::i18n::item_name(item);
    return name.empty() ? item : name;
}

std::vector<Entry> owned_entries(sh::items::QuickActionsHost& host) {
    std::vector<Entry> out;
    const sh::items::QuickActionsData& data = host.quick_data();
    for (const std::string& name : data.weapon_keys) {
        const int item = host.item_number(name);
        const int slot = sh::items::find_item_slot(host, item);
        if (slot < 0) continue;
        Entry e{item, false, item_name(name), {}};
        if (host.is_gun(item)) {
            const int ammo = sh::items::find_item_slot(host, host.ammo_item(item));
            e.count = std::to_string(host.loaded_rounds(item, slot)) + " / " +
                      std::to_string(ammo >= 0 ? host.slot_amount(ammo) : 0);
        }
        out.push_back(std::move(e));
    }
    for (const sh::items::QuickActionsData::Report& r : data.heal_report) {
        const int item = host.item_number(r.item);
        const int slot = sh::items::find_item_slot(host, item);
        if (slot < 0 || host.slot_amount(slot) <= 0) continue;
        out.push_back({item, true, item_name(r.item), "x " + std::to_string(host.slot_amount(slot))});
    }
    return out;
}

ov::Vertex vertex(float x, float y, const ov::Color& c) {
    const ov::Frame& frame = ov::overlay().frame();
    ov::Vertex v;
    v.x = x + frame.picture.x;
    v.y = y + frame.picture.y;
    ov::pack(c, v.rgba);
    return v;
}

// The part of the ring between two turns (0 the top, 1 once round clockwise).
void ring_part(float cx, float cy, float inner, float outer, double from, double to, const ov::Color& color) {
    const int steps = std::max(2, static_cast<int>(std::ceil((to - from) * 72.0)));
    std::vector<ov::Vertex> v;
    v.reserve(static_cast<std::size_t>(steps) * 6);
    const auto at = [&](double turn, float radius) {
        const double a = turn * 2.0 * std::numbers::pi;
        return vertex(cx + radius * static_cast<float>(std::sin(a)), cy - radius * static_cast<float>(std::cos(a)),
                      color);
    };
    for (int i = 0; i < steps; ++i) {
        const double a = from + (to - from) * i / steps, b = from + (to - from) * (i + 1) / steps;
        const ov::Vertex q[4] = {at(a, inner), at(a, outer), at(b, inner), at(b, outer)};
        for (const int k : {0, 1, 2, 2, 1, 3}) v.push_back(q[k]);
    }
    ov::overlay().list().triangles(ov::Space::Target, v, 0);
}

void draw() {
    const Wheel& w = wheel();
    if (!w.open || !ov::overlay().frame().valid()) return;
    ov::Overlay& o = ov::overlay();
    sh::hud::OverlayText& text = sh::hud::overlay_text();
    const float width = o.width(), height = o.height();
    const float cx = width * 0.5f, cy = height * 0.5f;
    const float outer = height * 0.27f, inner = height * 0.19f;
    const float px = std::max(11.0f, height / 34.0f);
    o.rect(ov::Space::Picture, {0.0f, 0.0f, width, height}, {0.0f, 0.0f, 0.0f, 0.45f});

    const int n = static_cast<int>(w.entries.size());
    const double gap = 0.003;
    for (int i = 0; i < n; ++i) {
        const Entry& e = w.entries[static_cast<std::size_t>(i)];
        const bool chosen = i == w.chosen;
        const double middle = static_cast<double>(i) / n, half = 0.5 / n - gap;
        const ov::Color fill = chosen   ? ov::Color{0.55f, 0.08f, 0.06f, 0.9f}
                               : e.heal ? ov::Color{0.16f, 0.26f, 0.17f, 0.8f}
                                        : ov::Color{0.17f, 0.16f, 0.15f, 0.8f};
        ring_part(cx, cy, inner, chosen ? outer * 1.05f : outer, middle - half, middle + half, fill);

        const double a = middle * 2.0 * std::numbers::pi;
        const float sx = static_cast<float>(std::sin(a)), sy = static_cast<float>(-std::cos(a));
        const sh::hud::TextAlign align = std::abs(sx) < 0.2f ? sh::hud::TextAlign::Centre
                                         : sx > 0.0f         ? sh::hud::TextAlign::Left
                                                             : sh::hud::TextAlign::Right;
        const float lines = e.count.empty() ? 1.0f : 1.9f;
        const float x = cx + sx * (outer * 1.12f);
        // A centred name keeps clear of its neighbours, which reach out sideways.
        const float out = align == sh::hud::TextAlign::Centre ? px * 1.5f : 0.0f;
        const float y = cy + sy * (outer * 1.12f + px * 0.55f * lines + out) - px * 0.6f * lines;
        const float light = chosen ? 1.0f : 0.72f;
        const float room = align == sh::hud::TextAlign::Centre ? width * 0.5f : width * 0.5f - std::abs(x - cx) - px;
        text.draw_fitted(e.name, px, x, y, room, {light, light, light, 1.0f}, align);
        if (!e.count.empty()) {
            text.draw(e.count, px * 0.8f, x, y + px * 1.15f, {light * 0.85f, light * 0.8f, light * 0.65f, 1.0f}, align);
        }
    }

    const std::string health = std::to_string(w.health) + " %";
    const float share = std::clamp(static_cast<float>(w.health) / 100.0f, 0.0f, 1.0f);
    text.draw(sh::i18n::ui_text("ui.wheel.health"), px * 0.8f, cx, cy - px * 1.3f, {0.7f, 0.7f, 0.7f, 1.0f},
              sh::hud::TextAlign::Centre);
    text.draw(health, px * 1.4f, cx, cy - px * 0.4f, {1.0f, 0.35f + 0.65f * share, 0.3f + 0.7f * share, 1.0f},
              sh::hud::TextAlign::Centre);
}

void close(bool take, sh::items::QuickActionsHost& host) {
    Wheel& w = wheel();
    w.open = false;
    sh::play::slow_for_wheel(false);
    if (!take || w.chosen < 0 || w.chosen >= static_cast<int>(w.entries.size())) return;
    const Entry& e = w.entries[static_cast<std::size_t>(w.chosen)];
    if (e.heal) {
        sh::items::quick_actions().heal_with(e.item, host);
    } else if (e.item != host.equipped_item()) {
        sh::items::quick_actions().equip_owned(e.item, host);
    }
}

}  // namespace

bool weapon_wheel_open() { return wheel().open; }

void weapon_wheel_update(bool held, int notches) {
    Wheel& w = wheel();
    sh::items::QuickActionsHost& host = sh::items::game_quick_actions_host();
    const bool allowed = sh::config::settings().weaponWheel != 0 && host.action_safe() && !host.console_open() &&
                         !host.debug_menu_open();
    // A key still held after a wheel that closed itself (a scene began) opens no new one.
    static bool s_was_held = false;
    const bool pressed = held && !s_was_held;
    s_was_held = held;
    if (w.open && (!held || !allowed)) {
        close(allowed, host);
        return;
    }
    if (!w.open) {
        if (!pressed || !allowed) return;
        w.entries = owned_entries(host);
        if (w.entries.empty()) return;
        static bool s_watch = false;
        if (!s_watch) {
            SDL_AddEventWatch(mouse_watch, nullptr);
            sh::debug::add_overlay_drawer(draw);
            s_watch = true;
        }
        w.pointer.reset();
        s_mouse_x = s_mouse_y = 0.0f;
        w.chosen = -1;
        for (std::size_t i = 0; i < w.entries.size(); ++i) {
            if (!w.entries[i].heal && w.entries[i].item == host.equipped_item()) w.chosen = static_cast<int>(i);
        }
        w.open = true;
    }
    w.health = host.health() >> 12;
    sh::play::slow_for_wheel(true);

    w.pointer.move(s_mouse_x.exchange(0.0f) / kMouseRadius, s_mouse_y.exchange(0.0f) / kMouseRadius);
    w.pointer.stick(sh::input::controller_axis(SDL_GAMEPAD_AXIS_RIGHTX) / 32767.0,
                    sh::input::controller_axis(SDL_GAMEPAD_AXIS_RIGHTY) / 32767.0);
    const int n = static_cast<int>(w.entries.size());
    if (const int at = w.pointer.choice(w.entries.size()); at >= 0) w.chosen = at;
    if (notches != 0) {
        w.pointer.reset();
        w.chosen = ((w.chosen < 0 ? 0 : w.chosen - notches) % n + n) % n;
    }
}

}  // namespace sh::ui
