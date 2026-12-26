// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/audio/pad_render.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sh::audio {
namespace {

constexpr double kMixRate = 44100.0;
constexpr double kTurn = 2.0 * std::numbers::pi;

// The mix comes in bursts of the output device's period (1024 frames as a rule). Reading starts with this many frames
// queued and leans towards that fill; each time it runs dry it asks for more.
constexpr double kFirstFill = 2048.0, kMoreFill = 512.0, kMostFill = 4096.0;
constexpr double kMostLean = 0.005;

// Above this an actuator is heard rather than felt.
constexpr double kLowPassHz = 200.0;
// The game's sounds hold little under 100 Hz (they were made for a television), so what a sound does over time also
// drives a tone the hand feels.
constexpr double kThumpHz = 72.0;
constexpr float kThump = 1.6f;
constexpr double kAttackSeconds = 0.002, kReleaseSeconds = 0.070;

// The two motors of a DualShock as the actuators play them: the light one a buzz, the heavy one a low rumble.
constexpr double kSmallMotorHz = 160.0, kLargeMotorHz = 58.0;
constexpr float kSmallMotor = 0.35f, kLargeMotor = 0.85f;
constexpr double kMotorSeconds = 0.012;

constexpr double kTestSeconds = 1.8;

// A beat of the heart: its two sounds, the second higher, shorter and softer. Each is a swell without an edge, twice
// over (two valves close, not quite together), of a few low tones that have no pitch in common and of muffled noise.
// The small speaker gives next to nothing under 100 Hz and turns whatever is above some 400 Hz into a metallic tick, so
// all of the sound sits between the two. The hand gets the same swells on one low tone.
constexpr double kPairSeconds = 0.6;  // the scripts' second stroke comes 0.25 or 0.5 s after the first
constexpr double kSecondSoundSeconds = 0.3;
constexpr double kSwellAt[2] = {0.022, 0.052}, kSwellLevel[2] = {1.0, 0.5};
constexpr double kSwellRise = 0.009, kSwellFall = 0.017;
constexpr double kHeartHz[4] = {98.0, 143.0, 197.0, 251.0}, kHeartPart[4] = {0.24, 0.36, 0.34, 0.22};
constexpr double kHeartPhase[4] = {0.0, 0.30, 0.65, 0.41};  // in turns
constexpr double kHeartHandHz = 48.0, kHeartBend = 0.25, kHeartBendSeconds = 0.03;
constexpr double kHeartNoiseLowHz = 110.0, kHeartNoiseHighHz = 260.0, kHeartNoisePart = 5.0;
constexpr double kHeartLowHz = 140.0, kHeartHighHz = 420.0;  // what the speaker is left with
constexpr double kHeartDrive = 1.2, kHeartGain = 2.2;
constexpr double kSecondSoundPitch = 1.2, kSecondSoundLength = 0.75, kSecondSoundLevel = 0.8;
constexpr double kBeatOwnsLightMotorSeconds = 0.25;

// How strong the swells are at `t` seconds of a sound.
double swell(double t) {
    double sum = 0.0;
    for (int i = 0; i < 2; ++i) {
        const double u = t - kSwellAt[i];
        const double rising = u / kSwellRise, falling = u / kSwellFall;
        sum += kSwellLevel[i] * (u < 0.0 ? std::exp(-rising * rising) : std::exp(-falling) * (1.0 + falling));
    }
    return sum;
}

float glide(double seconds, double rate) { return static_cast<float>(1.0 - std::exp(-1.0 / (seconds * rate))); }

// Straight up to three quarters, then bent so that it stays under 1.
float soft(float v) {
    constexpr float kKnee = 0.75f;
    const float a = std::fabs(v);
    if (a <= kKnee) {
        return v;
    }
    const float over = (a - kKnee) / (1.0f - kKnee);
    return std::copysign(kKnee + (1.0f - kKnee) * (over / (1.0f + over)), v);
}

float wave(double& phase, double hz, double rate) {
    phase += hz / rate;
    phase -= std::floor(phase);
    return static_cast<float>(std::sin(phase * kTurn));
}

}  // namespace

PadRenderer::PadRenderer(PadBus& bus) : bus_(bus), fill_(kFirstFill) {}

void PadRenderer::set_motors(std::uint8_t small_motor, std::uint8_t large_motor) {
    small_.store(small_motor, std::memory_order_relaxed);
    large_.store(large_motor, std::memory_order_relaxed);
}

void PadRenderer::beat(float speaker, float haptic) {
    beat_speaker_.store(speaker, std::memory_order_relaxed);
    beat_haptic_.store(haptic, std::memory_order_relaxed);
    beat_asked_.store(true, std::memory_order_release);
}

void PadRenderer::set_levels(float speaker, float haptics) {
    speaker_level_.store(std::clamp(speaker, 0.0f, 1.0f), std::memory_order_relaxed);
    haptic_level_.store(std::clamp(haptics, 0.0f, 1.0f), std::memory_order_relaxed);
}

// The next frame of the bus, silence while it is dry.
PadBusFrame PadRenderer::next_input() {
    PadBusFrame frame;
    if (flowing_ && bus_.pop(&frame, 1) == 0) {
        flowing_ = false;
        if (bus_.speaker_wanted() || bus_.haptics_wanted()) {
            fill_ = std::min(fill_ + kMoreFill, kMostFill);
        }
    }
    return frame;
}

PadFrame PadRenderer::next_beat(double rate) {
    if (beat_time_ >= kBeatOver) {
        return {};
    }
    const bool second = beat_time_ >= kSecondSoundSeconds;
    const double t = second ? beat_time_ - kSecondSoundSeconds : beat_time_;
    const double pitch = second ? kSecondSoundPitch : 1.0, length = second ? kSecondSoundLength : 1.0;
    const double level = swell(t / length) * (second ? kSecondSoundLevel : 1.0);
    beat_time_ += 1.0 / rate;

    const auto pass = [&](double& low, double in, double hz) {
        return low += (1.0 - std::exp(-kTurn * hz / rate)) * (in - low);
    };
    beat_turns_ += (1.0 + kHeartBend * std::exp(-t / kHeartBendSeconds)) * pitch / rate;
    double sound = 0.0;
    for (int i = 0; i < 4; ++i) {
        sound += kHeartPart[i] * std::sin((beat_turns_ * kHeartHz[i] + kHeartPhase[i]) * kTurn);
    }

    beat_seed_ = beat_seed_ * 1664525u + 1013904223u;
    double noise = static_cast<double>(beat_seed_) / 2147483648.0 - 1.0;
    for (double& low : beat_noise_) {
        noise = pass(low, noise, kHeartNoiseHighHz * pitch);
    }
    sound += (noise - pass(beat_noise_low_, noise, kHeartNoiseLowHz)) * kHeartNoisePart;

    // Bent first and muffled after, so that the bending adds no edge.
    double heard = std::tanh(kHeartDrive * level * sound);
    heard -= pass(beat_low_, heard, kHeartLowHz);
    for (double& low : beat_muffle_) {
        heard = pass(low, heard, kHeartHighHz * pitch);
    }
    const auto hand = static_cast<float>(std::sin(beat_turns_ * kHeartHandHz * kTurn) * level) * beat_to_haptic_;
    return {static_cast<float>(heard * kHeartGain) * beat_to_speaker_, hand, hand};
}

void PadRenderer::render(PadFrame* out, std::uint32_t frames, double rate) {
    const double queued = bus_.queued();
    if (!flowing_ && queued >= fill_) {
        flowing_ = true;
        lean_ = 0.0;
    }
    if (flowing_) {
        // Far more than the fill is sound that comes late: a pad that was away, a stalled thread.
        PadBusFrame late;
        for (double over = queued - fill_ - kFirstFill; over > 0.0 && bus_.pop(&late, 1) != 0; over -= 1.0) {
        }
        const double wanted = std::clamp((bus_.queued() - fill_) / fill_, -1.0, 1.0) * kMostLean;
        lean_ += (wanted - lean_) * 0.05;
    }
    const double step = kMixRate / rate * (1.0 + lean_);

    const float speaker_level = speaker_level_.load(std::memory_order_relaxed);
    const float haptic_level = haptic_level_.load(std::memory_order_relaxed);
    const float small_to = small_.load(std::memory_order_relaxed) != 0 ? kSmallMotor : 0.0f;
    const float large_to = static_cast<float>(large_.load(std::memory_order_relaxed)) / 255.0f * kLargeMotor;
    const float low = static_cast<float>(1.0 - std::exp(-kTurn * kLowPassHz / rate));
    const float attack = glide(kAttackSeconds, rate), release = glide(kReleaseSeconds, rate);
    const float motor = glide(kMotorSeconds, rate);
    if (test_asked_.exchange(false, std::memory_order_acquire)) {
        test_time_ = 0.0;
    }
    if (beat_asked_.exchange(false, std::memory_order_acquire)) {
        beat_buzz_time_ = 0.0;
        beat_to_speaker_ = beat_speaker_.load(std::memory_order_relaxed);
        beat_to_haptic_ = beat_haptic_.load(std::memory_order_relaxed);
        if (beat_time_ >= kPairSeconds) {
            beat_time_ = beat_turns_ = 0.0;
        }
    }

    const auto feel = [&](Side& side, float in, float thump) {
        side.low1 += low * (in - side.low1);
        side.low2 += low * (side.low1 - side.low2);
        const float level = std::fabs(in);
        side.envelope += (level > side.envelope ? attack : release) * (level - side.envelope);
        return side.low2 + side.envelope * kThump * thump;
    };

    for (std::uint32_t i = 0; i < frames; ++i) {
        position_ += step;
        while (position_ >= 1.0) {
            position_ -= 1.0;
            before_ = after_;
            after_ = next_input();
        }
        const auto t = static_cast<float>(position_);
        const auto between = [t](std::int16_t a, std::int16_t b) {
            return (static_cast<float>(a) + static_cast<float>(b - a) * t) / 32768.0f;
        };
        float speaker = between(before_.speaker, after_.speaker);
        const float thump = wave(thump_phase_, kThumpHz, rate);
        float left = feel(left_, between(before_.left, after_.left), thump);
        float right = feel(right_, between(before_.right, after_.right), thump);

        // The game beats the heart with the light motor: where the stroke is felt here, its buzz stays out.
        const bool beating = beat_to_haptic_ > 0.0f && beat_buzz_time_ < kBeatOwnsLightMotorSeconds;
        beat_buzz_time_ += 1.0 / rate;
        small_now_ += motor * ((beating ? 0.0f : small_to) - small_now_);
        large_now_ += motor * (large_to - large_now_);
        // The heavy motor sat in the left grip and the light one in the right; each is felt a little on the far side.
        const float heavy = large_now_ * wave(large_phase_, kLargeMotorHz, rate);
        const float light = small_now_ * wave(small_phase_, kSmallMotorHz, rate);
        left += heavy + light * 0.5f;
        right += heavy * 0.7f + light;

        const PadFrame beat = next_beat(rate);
        speaker += beat.speaker;
        left += beat.left;
        right += beat.right;

        if (test_time_ >= 0.0) {
            const auto tone = static_cast<float>(std::sin(test_time_ * kTurn * 660.0));
            const auto buzz = static_cast<float>(std::sin(test_time_ * kTurn * 90.0));
            speaker += test_time_ < 0.6 ? tone * 0.4f : 0.0f;
            left += test_time_ >= 0.6 && test_time_ < 1.1 ? buzz * 0.7f : 0.0f;
            right += test_time_ >= 1.3 ? buzz * 0.7f : 0.0f;
            test_time_ += 1.0 / rate;
            if (test_time_ > kTestSeconds) {
                test_time_ = -1.0;
            }
        }

        out[i].speaker = soft(speaker * speaker_level);
        out[i].left = soft(left) * haptic_level;
        out[i].right = soft(right) * haptic_level;
    }
}

}  // namespace sh::audio
