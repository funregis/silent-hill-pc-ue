// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/audio/pad_bus.h"

#include <algorithm>

#include "formats/common/json.h"

namespace sh::audio {
namespace {

// A level in percent, 0..200, as a part of kPadUnity.
bool level(const json::Value& object, const char* key, std::int16_t& out, std::string& error) {
    const json::Value* v = object.find(key);
    if (v == nullptr) {
        return true;
    }
    if (!v->is_integer() || v->integer() < 0 || v->integer() > 200) {
        error = std::string("\"") + key + "\" must be an integer in 0..200";
        return false;
    }
    out = static_cast<std::int16_t>((v->integer() * kPadUnity + 50) / 100);
    return true;
}

bool route(const json::Value& object, PadRoute& out, std::string& error) {
    if (!object.is_object()) {
        error = "a route must be an object";
        return false;
    }
    return level(object, "speaker", out.speaker, error) && level(object, "room", out.room, error) &&
           level(object, "haptic", out.haptic, error);
}

}  // namespace

Result<PadAudioRules> PadAudioRules::parse(std::string_view json_text) {
    using R = Result<PadAudioRules>;
    const Result<json::Value> doc = json::parse(json_text);
    if (!doc) {
        return R::fail(doc.error());
    }
    PadAudioRules rules;
    std::string error;
    const json::Value* sounds = doc.value().find("sounds");
    if (sounds == nullptr || !sounds->is_object()) {
        return R::fail("\"sounds\" must be an object");
    }
    for (const json::Value::Member& m : sounds->members()) {
        PadRoute r;
        if (!route(m.second, r, error)) {
            return R::fail("sound \"" + m.first + "\": " + error);
        }
        rules.sounds.emplace_back(m.first, r);
    }
    const json::Value* lines = doc.value().find("voice_lines");
    if (lines == nullptr || !lines->is_array()) {
        return R::fail("\"voice_lines\" must be an array");
    }
    for (const json::Value& e : lines->array()) {
        const json::Value* line = e.is_object() ? e.find("line") : nullptr;
        if (line == nullptr || !line->is_integer() || line->integer() < 0 || line->integer() > 65535) {
            return R::fail("a voice line needs its row number \"line\"");
        }
        PadRoute r;
        if (!route(e, r, error)) {
            return R::fail("voice line " + std::to_string(line->integer()) + ": " + error);
        }
        rules.lines[static_cast<int>(line->integer())] = r;
    }
    const json::Value* heartbeat = doc.value().find("heartbeat");
    if (heartbeat != nullptr && !route(*heartbeat, rules.heartbeat, error)) {
        return R::fail("\"heartbeat\": " + error);
    }
    const json::Value* pickup = doc.value().find("pickup");
    if (pickup != nullptr && !route(*pickup, rules.pickup, error)) {
        return R::fail("\"pickup\": " + error);
    }
    return R::ok(std::move(rules));
}

PadRoutes::PadRoutes(const PadAudioRules& rules, const std::function<int(std::string_view)>& sound_number)
    : lines_(rules.lines), heartbeat_(rules.heartbeat), pickup_(rules.pickup) {
    for (const auto& [name, r] : rules.sounds) {
        const int id = sound_number(name);
        if (id >= 0) {
            effects_[id] = r;
        }
    }
}

PadRoute PadRoutes::effect(int sound) const {
    const auto it = effects_.find(sound);
    return it != effects_.end() ? it->second : PadRoute{};
}

PadRoute PadRoutes::line(int line) const {
    const auto it = lines_.find(line);
    return it != lines_.end() ? it->second : PadRoute{};
}

void PadBus::push(const PadBusFrame* frames, std::uint32_t count) {
    const std::uint32_t write = write_.load(std::memory_order_relaxed);
    const std::uint32_t room = kFrames - (write - read_.load(std::memory_order_acquire));
    const std::uint32_t n = std::min(count, room);
    for (std::uint32_t i = 0; i < n; ++i) {
        ring_[(write + i) & (kFrames - 1)] = frames[i];
    }
    write_.store(write + n, std::memory_order_release);
}

std::uint32_t PadBus::pop(PadBusFrame* out, std::uint32_t count) {
    const std::uint32_t read = read_.load(std::memory_order_relaxed);
    const std::uint32_t n = std::min(count, write_.load(std::memory_order_acquire) - read);
    for (std::uint32_t i = 0; i < n; ++i) {
        out[i] = ring_[(read + i) & (kFrames - 1)];
    }
    read_.store(read + n, std::memory_order_release);
    return n;
}

std::uint32_t PadBus::queued() const {
    return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
}

}  // namespace sh::audio
