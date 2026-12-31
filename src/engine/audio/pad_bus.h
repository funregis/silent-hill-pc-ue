// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The sound a controller plays itself: a DualSense has a speaker and two voice coil actuators that take a waveform.
// gamedata/config/pad_audio.json names the sounds that go there; the mixer (engine.cpp) copies their voices into a
// PadBus beside the mix, and the pad's own output (src/audio/pad) takes them from it through a PadRenderer.
// While nothing takes the bus the mix is what it is without it, sample for sample.

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "formats/common/status.h"

namespace sh::audio {

// How much of a sound goes where, of kPadUnity: the pad's speaker, the room (the game's own output, while the speaker
// plays the sound too) and the actuators.
inline constexpr int kPadUnity = 256;
struct PadRoute {
    std::int16_t speaker = 0;
    std::int16_t room = kPadUnity;
    std::int16_t haptic = 0;

    bool any() const { return speaker != 0 || haptic != 0; }
    bool operator==(const PadRoute&) const = default;
};

// gamedata/config/pad_audio.json: levels in percent, effects by sound name, voice lines by their row number, the
// heartbeat, which the game has no sound for (PadRenderer::beat makes it), and the menu's confirm sound where it takes
// an item up.
struct PadAudioRules {
    std::vector<std::pair<std::string, PadRoute>> sounds;
    std::unordered_map<int, PadRoute> lines;
    PadRoute heartbeat;
    PadRoute pickup;

    static Result<PadAudioRules> parse(std::string_view json_text);
};

// The rules by the running game's sound numbers; a sound without a rule has the empty route.
class PadRoutes {
public:
    PadRoutes() = default;
    PadRoutes(const PadAudioRules& rules, const std::function<int(std::string_view)>& sound_number);
    PadRoute effect(int sound) const;
    PadRoute line(int line) const;
    const PadRoute& heartbeat() const { return heartbeat_; }
    const PadRoute& pickup() const { return pickup_; }

private:
    std::unordered_map<int, PadRoute> effects_;
    std::unordered_map<int, PadRoute> lines_;
    PadRoute heartbeat_;
    PadRoute pickup_;
};

// One frame at the mix rate, 16-bit full scale.
struct PadBusFrame {
    std::int16_t speaker = 0;
    std::int16_t left = 0, right = 0;  // the actuators
};

// The same while it is mixed.
struct PadMix {
    std::int32_t speaker = 0;
    std::int32_t left = 0, right = 0;

    void add(const PadRoute& route, std::int32_t l, std::int32_t r) {
        speaker += ((l + r) / 2 * route.speaker) / kPadUnity;
        left += (l * route.haptic) / kPadUnity;
        right += (r * route.haptic) / kPadUnity;
    }
};

// What the mixer hands to the pad: one writer (the mixer's thread) and one reader (the pad's thread), no lock.
class PadBus {
public:
    static constexpr std::uint32_t kFrames = 8192;  // a power of two

    // Which parts are wanted; both off is an idle bus the mixer does not write to.
    void want(bool speaker, bool haptics) {
        wanted_.store((speaker ? 1 : 0) | (haptics ? 2 : 0), std::memory_order_release);
    }
    bool speaker_wanted() const { return (wanted_.load(std::memory_order_acquire) & 1) != 0; }
    bool haptics_wanted() const { return (wanted_.load(std::memory_order_acquire) & 2) != 0; }

    // Frames that find no room are dropped.
    void push(const PadBusFrame* frames, std::uint32_t count);
    std::uint32_t pop(PadBusFrame* out, std::uint32_t count);
    std::uint32_t queued() const;

private:
    std::array<PadBusFrame, kFrames> ring_{};
    std::atomic<std::uint32_t> write_{0}, read_{0};
    std::atomic<int> wanted_{0};
};

}  // namespace sh::audio
