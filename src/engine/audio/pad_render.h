// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The waveforms of a DualSense's speaker and actuators, made from the PadBus and from the levels of the game's two
// rumble motors, at the rate of whoever plays them. No device here: src/audio/pad sends the frames.
//
// The pad's clock and the sound device's are not the same, so the bus is read at a rate that leans by up to half a
// percent to keep it at an even fill.

#include "engine/audio/pad_bus.h"

#include <atomic>
#include <cstdint>

namespace sh::audio {

// Full scale is 1.
struct PadFrame {
    float speaker = 0.0f;
    float left = 0.0f, right = 0.0f;
};

class PadRenderer {
public:
    explicit PadRenderer(PadBus& bus);

    // From any thread. The actuator bytes of the game's vibration (byte 0 the small on/off motor, byte 1 the large
    // one), the speaker's level and the actuators' (0..1).
    void set_motors(std::uint8_t small_motor, std::uint8_t large_motor);
    void set_levels(float speaker, float haptics);
    // A tone in the speaker and a pulse in the left, then the right grip: the console's pad_test.
    void play_test() { test_asked_.store(true, std::memory_order_release); }

    // A stroke of the game's heartbeat, at these levels (1 as it is) in the speaker and the actuators; from one thread.
    // The game gives two a beat, more or less apart; the first plays both sounds of the heart at their own distance and
    // one soon after it adds none. Where the actuators give it, the light motor, whose buzz the game beats the heart
    // with, is silent for the stroke.
    void beat(float speaker, float haptic);

    // The next `frames` at `rate`; on the one thread that plays the pad.
    void render(PadFrame* out, std::uint32_t frames, double rate);

private:
    static constexpr double kBeatOver = 1.0;  // seconds; longer ago than any beat sounds or pairs

    PadBusFrame next_input();
    PadFrame next_beat(double rate);

    PadBus& bus_;
    std::atomic<std::uint8_t> small_{0}, large_{0};
    std::atomic<float> speaker_level_{1.0f}, haptic_level_{1.0f};
    std::atomic<bool> test_asked_{false};
    std::atomic<float> beat_speaker_{0.0f}, beat_haptic_{0.0f};
    std::atomic<bool> beat_asked_{false};

    // Reading the bus.
    bool flowing_ = false;  // enough was queued to start reading; false again once it ran dry
    double fill_;           // the frames kept queued
    double lean_ = 0.0;
    double position_ = 1.0;  // between before_ and after_
    PadBusFrame before_, after_;

    // The actuators.
    struct Side {
        float low1 = 0.0f, low2 = 0.0f;  // the low pass
        float envelope = 0.0f;
    };
    Side left_, right_;
    float small_now_ = 0.0f, large_now_ = 0.0f;
    double thump_phase_ = 0.0, small_phase_ = 0.0, large_phase_ = 0.0;
    double test_time_ = -1.0;

    // The heart: the time since its last beat started and since the game's last stroke.
    double beat_time_ = kBeatOver, beat_buzz_time_ = kBeatOver;
    double beat_turns_ = 0.0;                           // the turns of a tone of 1 Hz
    double beat_noise_[3] = {}, beat_noise_low_ = 0.0;  // filters of the noise
    double beat_low_ = 0.0, beat_muffle_[4] = {};       // and of the sound
    std::uint32_t beat_seed_ = 1;
    float beat_to_speaker_ = 0.0f, beat_to_haptic_ = 0.0f;
};

}  // namespace sh::audio
