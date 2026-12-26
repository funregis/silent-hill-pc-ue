// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The reports of a DualSense, as bytes: the state that turns its speaker and actuators on, and over Bluetooth, where
// the pad is no sound device, the reports that carry the sound itself. No device here (src/audio/pad sends them).
//
// A Bluetooth sound report is a run of blocks (a tag with bit 7 set, a length, the data) closed by a CRC-32:
//   0x91  7 bytes   what is on and how much the pad buffers, a counter last
//   0x90  63 bytes  the state of the pad (all zero: nothing changes)
//   0x92  64 bytes  the actuators: 32 frames of signed 8-bit stereo at 3 kHz
//   0x93  200 bytes the speaker: one 10 ms Opus packet of 48 kHz stereo at 160 kbit/s
// One report covers 32 / 3000 s = 10.667 ms, so the pad plays the 480 frames of an Opus packet over that time: the
// sound is given at 45 kHz, the actuators' 3 kHz being every fifteenth frame of it.

#include "engine/audio/pad_render.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

struct OpusEncoder;

namespace sh::audio {

inline constexpr std::uint16_t kSonyVendor = 0x054C;
inline constexpr std::uint16_t kDualSenseProduct = 0x0CE6;
inline constexpr std::uint16_t kDualSenseEdgeProduct = 0x0DF2;

// The pad's effect state, as SDL_SendGamepadEffect takes it. `speaker` sends the sound to the built-in speaker at
// full level (without it the headphone jack gets the sound again); the actuators' power and low pass are set for
// waveforms either way.
std::array<std::uint8_t, 47> dualsense_audio_state(bool speaker);

class DualSenseReports {
public:
    static constexpr std::uint32_t kFrames = 480;  // of render() in one report
    static constexpr double kRate = 45000.0;       // the rate to render them at
    static constexpr std::uint64_t kPeriodNs = 32ull * 1'000'000'000ull / 3000ull;

    DualSenseReports();
    ~DualSenseReports();
    DualSenseReports(const DualSenseReports&) = delete;
    DualSenseReports& operator=(const DualSenseReports&) = delete;

    // The report of the next kFrames frames; with `speaker` it holds the speaker's block too.
    std::span<const std::uint8_t> next(std::span<const PadFrame, kFrames> frames, bool speaker);

private:
    struct EncoderFree {
        void operator()(OpusEncoder* encoder) const;
    };
    std::unique_ptr<OpusEncoder, EncoderFree> encoder_;
    std::vector<std::uint8_t> report_;
    std::uint8_t sequence_ = 0;  // 4 bits
    std::uint8_t counter_ = 0;
};

// The CRC-32 that closes a Bluetooth output report, over the transport's header byte 0xA2 and the report.
std::uint32_t dualsense_report_crc(std::span<const std::uint8_t> report);

}  // namespace sh::audio
