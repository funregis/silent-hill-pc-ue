// SPDX-License-Identifier: GPL-3.0-or-later
//
// The modern play options (config.cfg dodge, hit_feel, stealth, weapon_wheel): their numbers
// (gamedata/config/modern_play.json), and the state of the dodge and of a blow's weight over the frames. The running
// game's side is entities/game/modern_play_host.h.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "formats/common/status.h"

namespace sh::play {

enum class Blow : std::uint8_t { Light, Heavy, Gun, Blast, Struck };
inline constexpr std::size_t kBlowKinds = 5;

struct BlowFeel {
    double hold_s = 0.0;
    int slow_percent = 100;
    double shake_px = 0.0;
    double shake_s = 0.0;
    int push_percent = 0;
};

struct ModernPlayData {
    double dodge_distance_m = 2.4;
    double dodge_s = 0.34;
    double dodge_safe_s = 0.28;
    double dodge_rest_s = 0.45;
    double dodge_lean_deg = 24.0;
    std::array<BlowFeel, kBlowKinds> blows;
    int sight_percent = 50;
    int noise_percent = 40;
    int wheel_slow_percent = 10;

    static Result<ModernPlayData> parse(std::string_view json);
};

// Harry's dodge: a push along one heading that starts fast and dies away.
class Dodge {
public:
    // False while one runs or he rests from the last. `heading` in game angles (4096 a turn).
    bool start(int heading, const ModernPlayData& data);
    // The way (metres) of a frame of `seconds`, 0 when none runs.
    double step(double seconds, const ModernPlayData& data);
    void stop() { *this = Dodge{}; }

    bool running() const { return running_; }
    bool safe(const ModernPlayData& data) const { return running_ && time_ < data.dodge_safe_s; }
    int heading() const { return heading_; }
    // 0 .. 1 .. 0 over the dodge.
    double lean(const ModernPlayData& data) const;

private:
    bool running_ = false;
    double time_ = 0.0;
    double rest_ = 0.0;
    int heading_ = 0;
};

// The heading of a dodge asked now: his way when he moves, else the side he turns to, else back.
int dodge_heading(int facing, int travel, bool moving, bool left, bool right);

// The weight of a blow: the clock held a moment and the picture shaken. Runs on real time.
class HitFeel {
public:
    void land(const BlowFeel& feel);
    void step(double seconds);
    void stop() { *this = HitFeel{}; }

    int clock_percent() const { return hold_ > 0.0 ? slow_ : 100; }
    // The picture's offset now, pixels of a 240 line picture.
    std::array<int, 2> shake() const;

private:
    double hold_ = 0.0;
    int slow_ = 100;
    double shake_time_ = 0.0;
    double shake_length_ = 0.0;
    double shake_px_ = 0.0;
};

// `delta` (Q12 seconds) at `percent` of the clock; a running clock never stops: a step of 0 is a pause to the game.
std::int32_t slowed(std::int32_t delta, int percent);

}  // namespace sh::play
