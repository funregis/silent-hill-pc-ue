// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/player/modern_play.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "formats/common/json.h"

namespace sh::play {

namespace {

using sh::json::Value;

double number(const Value* parent, const char* key, double fallback, double lowest, double highest) {
    const Value* v = parent != nullptr ? parent->find(key) : nullptr;
    return v != nullptr && v->is_number() ? std::clamp(v->number(), lowest, highest) : fallback;
}

int percent(const Value* parent, const char* key, int fallback, int lowest, int highest) {
    return static_cast<int>(std::lround(number(parent, key, fallback, lowest, highest)));
}

constexpr std::array<const char*, kBlowKinds> kBlowNames = {"light", "heavy", "gun", "blast", "struck"};

}  // namespace

Result<ModernPlayData> ModernPlayData::parse(std::string_view json) {
    const Result<Value> doc = sh::json::parse(json);
    if (!doc) return Result<ModernPlayData>::fail("config/modern_play.json: " + doc.error());
    if (!doc.value().is_object()) return Result<ModernPlayData>::fail("config/modern_play.json: not an object");
    ModernPlayData d;
    const Value* dodge = doc.value().find("dodge");
    d.dodge_distance_m = number(dodge, "distance_m", d.dodge_distance_m, 0.0, 6.0);
    d.dodge_s = number(dodge, "seconds", d.dodge_s, 0.05, 2.0);
    d.dodge_safe_s = number(dodge, "safe_s", d.dodge_safe_s, 0.0, 2.0);
    d.dodge_rest_s = number(dodge, "rest_s", d.dodge_rest_s, 0.0, 10.0);
    d.pursuit_s = number(doc.value().find("pursuit"), "seconds", d.pursuit_s, 0.0, 600.0);
    const Value* feel = doc.value().find("hit_feel");
    for (std::size_t i = 0; i < kBlowKinds; ++i) {
        const Value* blow = feel != nullptr ? feel->find(kBlowNames[i]) : nullptr;
        BlowFeel& b = d.blows[i];
        b.hold_s = number(blow, "hold_s", b.hold_s, 0.0, 0.5);
        b.slow_percent = percent(blow, "slow_percent", b.slow_percent, 1, 100);
        b.shake_px = number(blow, "shake_px", b.shake_px, 0.0, 12.0);
        b.shake_s = number(blow, "shake_s", b.shake_s, 0.0, 1.0);
        b.push_percent = percent(blow, "push_percent", b.push_percent, 0, 200);
    }
    const Value* stealth = doc.value().find("stealth");
    d.sight_percent = percent(stealth, "sight_percent", d.sight_percent, 5, 100);
    d.noise_percent = percent(stealth, "noise_percent", d.noise_percent, 0, 100);
    const Value* wheel = doc.value().find("weapon_wheel");
    d.wheel_slow_percent = percent(wheel, "slow_percent", d.wheel_slow_percent, 1, 100);
    d.wheel_pad_hold_s = number(wheel, "pad_hold_s", d.wheel_pad_hold_s, 0.0, 5.0);
    d.gun_reach_times = percent(doc.value().find("guns"), "reach_times", d.gun_reach_times, 1, 5);
    const Value* melee = doc.value().find("melee");
    d.melee_near_m = number(melee, "near_m", d.melee_near_m, 0.0, 2.0);
    d.melee_half_angle_deg = number(melee, "half_angle_deg", d.melee_half_angle_deg, 0.0, 180.0);
    const Value* interact = doc.value().find("interact");
    d.interact_reach_m = number(interact, "reach_m", d.interact_reach_m, 0.0, 4.0);
    d.interact_half_angle_deg = number(interact, "half_angle_deg", d.interact_half_angle_deg, 0.0, 180.0);
    d.stack_limit = percent(doc.value().find("stacks"), "limit", d.stack_limit, 0, 999);
    return Result<ModernPlayData>::ok(std::move(d));
}

bool Dodge::start(const ModernPlayData& data) {
    if (running_ || rest_ > 0.0) return false;
    running_ = true;
    time_ = 0.0;
    rest_ = data.dodge_rest_s;
    return true;
}

double Dodge::step(double seconds, const ModernPlayData& data) {
    if (!running_) {
        rest_ = std::max(0.0, rest_ - seconds);
        return 0.0;
    }
    // Way covered: 1 - (1 - t)^2, so the speed falls evenly to a stand.
    const auto covered = [&](double t) {
        const double left = 1.0 - std::min(1.0, t / data.dodge_s);
        return data.dodge_distance_m * (1.0 - left * left);
    };
    const double before = covered(time_);
    time_ += seconds;
    const double way = covered(time_) - before;
    if (time_ >= data.dodge_s) running_ = false;
    return way;
}

void HitFeel::land(const BlowFeel& feel) {
    // Pellets of one shot and targets of one swing land together: the longest and strongest count, not their sum.
    if (feel.hold_s > hold_) {
        hold_ = feel.hold_s;
        slow_ = feel.slow_percent;
    }
    const double left = shake_length_ > 0.0 ? shake_px_ * (1.0 - shake_time_ / shake_length_) : 0.0;
    if (feel.shake_px > left && feel.shake_s > 0.0) {
        shake_px_ = feel.shake_px;
        shake_length_ = feel.shake_s;
        shake_time_ = 0.0;
    }
}

void HitFeel::step(double seconds) {
    hold_ = std::max(0.0, hold_ - seconds);
    if (shake_length_ > 0.0 && (shake_time_ += seconds) >= shake_length_) shake_length_ = 0.0;
}

std::array<int, 2> HitFeel::shake() const {
    if (shake_length_ <= 0.0) return {0, 0};
    const double force = shake_px_ * (1.0 - shake_time_ / shake_length_);
    return {static_cast<int>(std::lround(force * std::sin(shake_time_ * 95.0 + 0.6))),
            static_cast<int>(std::lround(force * std::cos(shake_time_ * 120.0)))};
}

std::int32_t slowed(std::int32_t delta, int percent) {
    if (delta <= 0 || percent >= 100) return delta;
    return std::max(1, static_cast<std::int32_t>(static_cast<std::int64_t>(delta) * percent / 100));
}

}  // namespace sh::play
