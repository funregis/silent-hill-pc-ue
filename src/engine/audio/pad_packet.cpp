// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/audio/pad_packet.h"

#include <opus.h>

#include <algorithm>
#include <cmath>

namespace sh::audio {
namespace {

// The bytes of the effect state and their bits.
constexpr std::size_t kValid0 = 0, kValid1 = 1, kSpeakerVolume = 5, kAudioPath = 7, kMotorPower = 36, kSpeakerGain = 37,
                      kHapticLowPass = 39;
constexpr std::uint8_t kSetSpeakerVolume = 0x20, kSetAudioPath = 0x80;                           // kValid0
constexpr std::uint8_t kSetHapticLowPass = 0x20, kSetMotorPower = 0x40, kSetSpeakerGain = 0x80;  // kValid1
constexpr std::uint8_t kSpeakerFull = 0x64;    // the top of the range the pad uses (0x3D..0x64)
constexpr std::uint8_t kPathSpeaker = 3 << 4;  // the right channel to the speaker, nothing to the headphones
constexpr std::uint8_t kSpeakerPreGain = 2;

constexpr std::uint8_t kBlock = 0x80;
constexpr std::uint8_t kControlBlock = 0x11, kStateBlock = 0x10, kHapticBlock = 0x12, kSpeakerBlock = 0x13;
constexpr std::size_t kControlBytes = 7, kStateBytes = 63, kHapticBytes = 64, kSpeakerBytes = 200;
constexpr std::uint8_t kAllButMicrophone = 0xFE;
// How much the pad buffers, in its own units; lower is sooner and breaks up earlier on a busy radio.
constexpr std::uint8_t kPadBuffer = 32;

constexpr std::uint8_t kHapticReport = 0x32, kSpeakerReport = 0x36;
constexpr std::size_t kHapticReportBytes = 142, kSpeakerReportBytes = 398;
constexpr std::size_t kCrcBytes = 4;

constexpr std::uint32_t crc_step(std::uint32_t crc, std::uint8_t byte) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
        crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0u);
    }
    return crc;
}

std::uint8_t sample8(float v) {
    return static_cast<std::uint8_t>(static_cast<std::int8_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f)));
}

}  // namespace

std::array<std::uint8_t, 47> dualsense_audio_state(bool speaker) {
    std::array<std::uint8_t, 47> state{};
    state[kValid0] = kSetAudioPath;
    state[kValid1] = kSetHapticLowPass | kSetMotorPower;
    state[kMotorPower] = 0;  // no reduction
    state[kHapticLowPass] = 1;
    if (speaker) {
        state[kValid0] |= kSetSpeakerVolume;
        state[kValid1] |= kSetSpeakerGain;
        state[kSpeakerVolume] = kSpeakerFull;
        state[kAudioPath] = kPathSpeaker;
        state[kSpeakerGain] = kSpeakerPreGain;
    }
    return state;
}

std::uint32_t dualsense_report_crc(std::span<const std::uint8_t> report) {
    std::uint32_t crc = crc_step(0xFFFFFFFFu, 0xA2);
    for (const std::uint8_t byte : report) {
        crc = crc_step(crc, byte);
    }
    return ~crc;
}

void DualSenseReports::EncoderFree::operator()(OpusEncoder* encoder) const { opus_encoder_destroy(encoder); }

DualSenseReports::DualSenseReports() {
    int error = OPUS_OK;
    encoder_.reset(opus_encoder_create(48000, 2, OPUS_APPLICATION_RESTRICTED_LOWDELAY, &error));
    if (error != OPUS_OK) {
        encoder_.reset();
        return;
    }
    // The block has a fixed size: 200 bytes for each 10 ms.
    opus_encoder_ctl(encoder_.get(), OPUS_SET_BITRATE(static_cast<opus_int32>(kSpeakerBytes) * 8 * 100));
    opus_encoder_ctl(encoder_.get(), OPUS_SET_VBR(0));
    opus_encoder_ctl(encoder_.get(), OPUS_SET_COMPLEXITY(5));
}

DualSenseReports::~DualSenseReports() = default;

std::span<const std::uint8_t> DualSenseReports::next(std::span<const PadFrame, kFrames> frames, bool speaker) {
    speaker = speaker && encoder_ != nullptr;
    report_.assign(speaker ? kSpeakerReportBytes : kHapticReportBytes, 0);
    std::size_t at = 0;
    const auto put = [&](std::uint8_t byte) { report_[at++] = byte; };

    put(speaker ? kSpeakerReport : kHapticReport);
    put(static_cast<std::uint8_t>(sequence_ << 4));
    sequence_ = (sequence_ + 1) & 0x0F;

    put(kControlBlock | kBlock);
    put(kControlBytes);
    put(kAllButMicrophone);
    for (int i = 0; i < 5; ++i) {
        put(kPadBuffer);
    }
    put(counter_++);

    if (speaker) {
        put(kStateBlock | kBlock);
        put(kStateBytes);
        at += kStateBytes;
    }

    put(kHapticBlock | kBlock);
    put(kHapticBytes);
    constexpr std::uint32_t kEach = kFrames / (kHapticBytes / 2);
    for (std::uint32_t i = 0; i < kFrames; i += kEach) {
        // The mean of the fifteen frames, which also takes out what 3 kHz cannot hold.
        float left = 0.0f, right = 0.0f;
        for (std::uint32_t j = i; j < i + kEach; ++j) {
            left += frames[j].left;
            right += frames[j].right;
        }
        put(sample8(left / kEach));
        put(sample8(right / kEach));
    }

    if (speaker) {
        std::array<float, kFrames * 2> pcm;
        for (std::uint32_t i = 0; i < kFrames; ++i) {
            pcm[2 * i] = pcm[2 * i + 1] = std::clamp(frames[i].speaker, -1.0f, 1.0f);
        }
        put(kSpeakerBlock | kBlock);
        put(kSpeakerBytes);
        if (opus_encode_float(encoder_.get(), pcm.data(), static_cast<int>(kFrames), report_.data() + at,
                              static_cast<opus_int32>(kSpeakerBytes)) < 0) {
            std::fill_n(report_.begin() + static_cast<std::ptrdiff_t>(at), kSpeakerBytes, std::uint8_t{0});
        }
    }

    const std::size_t body = report_.size() - kCrcBytes;
    const std::uint32_t crc = dualsense_report_crc(std::span(report_).first(body));
    for (std::size_t i = 0; i < kCrcBytes; ++i) {
        report_[body + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    }
    return report_;
}

}  // namespace sh::audio
