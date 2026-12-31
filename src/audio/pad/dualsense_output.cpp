// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/pad/dualsense_output.h"

#include "engine/audio/engine.h"
#include "engine/audio/pad_packet.h"
#include "engine/log/sh_log.h"
#include "engine/timing/vblank.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#ifdef __PROSPERO__
extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(std::int32_t user, std::int32_t type, std::int32_t index, std::uint32_t grain, std::uint32_t rate,
                    std::uint32_t format);
int sceAudioOutOutput(std::int32_t port, const void* samples);
int sceAudioOutClose(std::int32_t port);
}
#endif

namespace sh::audio {
namespace {

constexpr int kUsbRate = 48000;
// The pad's sound device appears a moment after its buttons do.
constexpr int kDeviceTries = 15;
constexpr int kDeviceTryMs = 1000;
// Without an update for this long the game is stalled: the motors stop, as SDL's own rumble would.
constexpr std::uint64_t kStalledMs = 250;
// Bluetooth: how long reports go on after the last sound, and how long the speaker's block stays in them.
constexpr int kTailReports = 40;
constexpr int kSpeakerTailReports = 90;
constexpr int kWriteFailures = 20;
constexpr float kSilence = 1.0f / 512.0f;

#ifdef __PROSPERO__
// The console's output of a pad's speaker: a port per signed-in user. The numbers are those open emulators list
// (shadPS4, KytyPS5); the output blocks while the grain before it plays.
constexpr int kPadSpeakerPort = 4;
constexpr std::uint32_t kFormatMono16 = 0, kFormatStereo16 = 1;
constexpr std::uint32_t kConsoleGrain = 256;
constexpr int kConsoleRetryMs = 3000;
#endif

// Points a pad's sound at its speaker or back at its headphone jack.
bool send_state(SDL_Gamepad* pad, bool speaker) {
#ifdef __PROSPERO__
    (void)pad, (void)speaker;  // the console's own business
    return true;
#else
    const auto state = dualsense_audio_state(speaker);
    return SDL_SendGamepadEffect(pad, state.data(), static_cast<int>(state.size()));
#endif
}

std::string lower(const char* text) {
    std::string out(text != nullptr ? text : "");
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string device_name(SDL_AudioDeviceID id) {
    const char* name = SDL_GetAudioDeviceName(id);
    return name != nullptr ? name : "";
}

struct PadDevice {
    SDL_AudioDeviceID id = 0;
    int channels = 0;
    int found = 0;  // how many pads' sound devices there are
};

// The pad's sound device by its name; an older Windows calls it "Wireless Controller", as it does a DualShock 4,
// which has two channels.
PadDevice find_device() {
    PadDevice best;
    int count = 0;
    SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
    for (int i = 0; ids != nullptr && i < count; ++i) {
        SDL_AudioSpec spec{};
        if (!SDL_GetAudioDeviceFormat(ids[i], &spec, nullptr)) {
            continue;
        }
        const std::string name = lower(SDL_GetAudioDeviceName(ids[i]));
        const bool named = name.find("dualsense") != std::string::npos;
        if (!named && !(name.find("wireless controller") != std::string::npos && spec.channels == 4)) {
            continue;
        }
        ++best.found;
        if (best.id == 0) {
            best.id = ids[i];
            best.channels = spec.channels;
        }
    }
    SDL_free(ids);
    return best;
}

}  // namespace

DualSenseOutput& DualSenseOutput::instance() {
    // Never destroyed: its thread may outlive the statics on the quick ways out of the process.
    static DualSenseOutput* output = new DualSenseOutput;
    return *output;
}

DualSenseOutput::DualSenseOutput() : renderer_(audio_engine().pad_bus()) {}

bool DualSenseOutput::supports(SDL_Gamepad* pad) {
    if (pad == nullptr || SDL_GetGamepadVendor(pad) != kSonyVendor) {
        return false;
    }
    const std::uint16_t product = SDL_GetGamepadProduct(pad);
    return product == kDualSenseProduct || product == kDualSenseEdgeProduct;
}

// Points the thread at the pad of this frame, or at nothing.
void DualSenseOutput::aim(const Frame& frame) {
    const bool wanted = frame.pad != nullptr && (frame.speaker > 0.0f || frame.haptics > 0.0f);
    const SDL_JoystickID id = wanted ? frame.id : 0;
    if (id == target_.id) {  // only this thread writes target_
        return;
    }
    if (id != 0 && !started_) {
        // A replay's clock drives the mix itself; nothing may take from it.
        if (timing::virtual_time::active() || !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            return;
        }
        started_ = true;
        thread_ = std::thread([this] { run(); });
    }
    if (id == 0 && frame.pad != nullptr && frame.id == state_id_) {
        // Switched off with the pad still here: its sound goes back to the headphone jack.
        send_state(frame.pad, false);
        state_id_ = 0;
    }
    Target next;
    next.serial = target_.serial + 1;
    next.id = id;
    if (id != 0) {
        next.bluetooth = SDL_GetGamepadConnectionState(frame.pad) == SDL_JOYSTICK_CONNECTION_WIRELESS;
        const char* path = SDL_GetGamepadPath(frame.pad);
        next.path = path != nullptr ? path : "";
#ifndef __PROSPERO__
        SH_LOG_INFO(INPUT, "DualSense: %s, looking for its speaker and actuators",
                    next.bluetooth ? "Bluetooth" : "USB");
#endif
    }
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        target_ = std::move(next);
        note_ = id != 0 ? "looking for the pad's speaker and actuators" : "no DualSense";
    }
    wake_.notify_all();
}

bool DualSenseOutput::update(const Frame& frame) {
    aim(frame);
    last_update_ms_.store(SDL_GetTicks(), std::memory_order_relaxed);
    PadBus& bus = audio_engine().pad_bus();
    const bool linked = target_.id != 0 && linked_serial_.load(std::memory_order_acquire) == target_.serial;
    const Link link = linked ? link_.load(std::memory_order_acquire) : Link::None;
    if (link == Link::None) {
        speaker_on_ = haptics_on_ = false;
        bus.want(false, false);
        renderer_.set_motors(0, 0);
        return false;
    }

    const bool speaker = frame.speaker > 0.0f && speaker_allowed_.load(std::memory_order_relaxed);
    const bool haptics = link == Link::Full && frame.haptics > 0.0f;
    if (state_serial_ != target_.serial || state_speaker_ != speaker) {
        if (haptics) {
            SDL_RumbleGamepad(frame.pad, 0, 0, 0);
        }
        if (!send_state(frame.pad, speaker)) {
            SH_LOG_WARN(INPUT, "DualSense: the speaker's state was not taken: %s", SDL_GetError());
        }
        state_serial_ = target_.serial;
        state_id_ = frame.id;
        state_speaker_ = speaker;
    }
    renderer_.set_levels(frame.speaker, frame.haptics);
    renderer_.set_motors(haptics && frame.vibration ? frame.small_motor : 0,
                         haptics && frame.vibration ? frame.large_motor : 0);
    speaker_on_ = speaker && frame.in_use;
    haptics_on_ = haptics && frame.vibration && frame.in_use;
    bus.want(speaker_on_, haptics_on_);
    return haptics;
}

void DualSenseOutput::beat(const PadRoute& route) {
    const auto part = [](bool on, int level) {
        return on ? static_cast<float>(level) / static_cast<float>(kPadUnity) : 0.0f;
    };
    const float speaker = part(speaker_on_, route.speaker), haptic = part(haptics_on_, route.haptic);
    if (speaker > 0.0f || haptic > 0.0f) {
        renderer_.beat(speaker, haptic);
    }
}

void DualSenseOutput::shutdown() {
    if (!started_) {
        return;
    }
    audio_engine().pad_bus().want(false, false);
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        ++target_.serial;
        target_.id = 0;
    }
    wake_.notify_all();
    thread_.join();
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    started_ = false;
}

std::string DualSenseOutput::status() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return note_;
}

bool DualSenseOutput::play_test() {
    if (link_.load(std::memory_order_acquire) == Link::None) {
        return false;
    }
    renderer_.play_test();
    return true;
}

bool DualSenseOutput::changed(const Target& target) {
    const std::lock_guard<std::mutex> lock(mutex_);
    return stop_ || target_.serial != target.serial;
}

bool DualSenseOutput::wait(const Target& target, int ms) {
    std::unique_lock<std::mutex> lock(mutex_);
    return !wake_.wait_for(lock, std::chrono::milliseconds(ms),
                           [&] { return stop_ || target_.serial != target.serial; });
}

void DualSenseOutput::run() {
    Target target;
    for (;;) {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [&] { return stop_ || target_.serial != target.serial; });
            if (stop_) {
                return;
            }
            target = target_;
        }
        if (target.id == 0) {
            continue;
        }
#ifdef __PROSPERO__
        play_console(target);
#else
        if (target.bluetooth) {
            play_bluetooth(target);
        } else {
            play_usb(target);
        }
#endif
        link_.store(Link::None, std::memory_order_release);
    }
}

void DualSenseOutput::open_link(Link link, bool speaker_allowed) {
    speaker_allowed_.store(speaker_allowed, std::memory_order_relaxed);
    link_.store(link, std::memory_order_release);
}

void DualSenseOutput::render(PadFrame* out, std::uint32_t frames, double rate) {
    if (SDL_GetTicks() - last_update_ms_.load(std::memory_order_relaxed) > kStalledMs) {
        renderer_.set_motors(0, 0);
    }
    renderer_.render(out, frames, rate);
}

// SDL calls this on its audio thread when the stream needs at least `needed` more bytes.
void SDLCALL DualSenseOutput::on_stream_wants(void* self, SDL_AudioStream* stream, int needed, int /*total*/) {
    auto& output = *static_cast<DualSenseOutput*>(self);
    const int channels = output.stream_channels_;
    std::array<PadFrame, 256> frames;
    std::array<float, 256 * 4> samples;
    int left = needed / static_cast<int>(sizeof(float)) / channels;
    while (left > 0) {
        const int n = std::min(left, static_cast<int>(frames.size()));
        output.render(frames.data(), static_cast<std::uint32_t>(n), kUsbRate);
        std::size_t at = 0;
        for (int i = 0; i < n; ++i) {
            const PadFrame& f = frames[static_cast<std::size_t>(i)];
            // The speaker plays the right channel; the left one is the same for a pad that routes it otherwise.
            samples[at++] = f.speaker;
            samples[at++] = f.speaker;
            if (channels == 4) {
                samples[at++] = f.left;
                samples[at++] = f.right;
            }
        }
        SDL_PutAudioStreamData(stream, samples.data(), static_cast<int>(at * sizeof(float)));
        left -= n;
    }
}

void DualSenseOutput::play_usb(const Target& target) {
    const auto note = [this](std::string text, bool warn) {
        if (warn) {
            SH_LOG_WARN(INPUT, "DualSense: %s", text.c_str());
        } else {
            SH_LOG_INFO(INPUT, "DualSense: %s", text.c_str());
        }
        const std::lock_guard<std::mutex> lock(mutex_);
        note_ = std::move(text);
    };

    PadDevice device;
    for (int i = 0; i < kDeviceTries; ++i) {
        device = find_device();
        if (device.id != 0) {
            break;
        }
        if (!wait(target, kDeviceTryMs)) {
            return;
        }
    }
    if (device.id == 0) {
        note("no sound device of the pad; plain rumble", true);
        return;
    }
    if (device.found > 1) {
        // Nothing tells which sound device belongs to which pad.
        note("several pads with a sound device; plain rumble, use Bluetooth for the others", true);
        return;
    }

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = device.channels >= 4 ? 4 : 2;
    spec.freq = kUsbRate;
    stream_channels_ = spec.channels;
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(device.id, &spec, &DualSenseOutput::on_stream_wants, this);
    if (stream == nullptr) {
        note(std::string("its sound device did not open: ") + SDL_GetError(), true);
        return;
    }
    SDL_ResumeAudioStreamDevice(stream);

    // Windows may take the pad as the default output when it is plugged in: the whole mix then plays there already.
    const std::string name = device_name(device.id);
    bool is_default = device_name(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) == name;
    const auto tell = [&] {
        std::string text =
            "USB, '" + name + "', " +
            (spec.channels == 4 ? "speaker and actuators" : "speaker only (the device is set to stereo)");
        if (is_default) {
            text += "; it is the system's default output, so no sound is moved to it";
        }
        note(std::move(text), is_default);
    };
    tell();
    linked_serial_.store(target.serial, std::memory_order_relaxed);
    open_link(spec.channels == 4 ? Link::Full : Link::SpeakerOnly, !is_default);

    while (wait(target, 2000)) {
        const bool now = device_name(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) == name;
        if (now != is_default) {
            is_default = now;
            speaker_allowed_.store(!is_default, std::memory_order_relaxed);
            tell();
        }
    }
    SDL_DestroyAudioStream(stream);  // closes the device and waits for a running callback
}

void DualSenseOutput::play_bluetooth(const Target& target) {
    const auto note = [this](std::string text) {
        SH_LOG_INFO(INPUT, "DualSense: %s", text.c_str());
        const std::lock_guard<std::mutex> lock(mutex_);
        note_ = std::move(text);
    };
    SDL_hid_device* device = target.path.empty() ? nullptr : SDL_hid_open_path(target.path.c_str());
    if (device == nullptr) {
        note(std::string("Bluetooth, the pad did not open for sound; plain rumble: ") + SDL_GetError());
        return;
    }
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    linked_serial_.store(target.serial, std::memory_order_relaxed);
    open_link(Link::Full, true);
    note("Bluetooth, speaker and actuators");

    DualSenseReports reports;
    std::array<PadFrame, DualSenseReports::kFrames> frames;
    int tail = 0, speaker_tail = 0, failures = 0;
    std::uint64_t due = SDL_GetTicksNS();
    while (!changed(target)) {
        render(frames.data(), static_cast<std::uint32_t>(frames.size()), DualSenseReports::kRate);
        const bool speaks = std::any_of(frames.begin(), frames.end(),
                                        [](const PadFrame& f) { return std::fabs(f.speaker) > kSilence; });
        const bool moves = std::any_of(frames.begin(), frames.end(), [](const PadFrame& f) {
            return std::fabs(f.left) > kSilence || std::fabs(f.right) > kSilence;
        });
        speaker_tail = speaks ? kSpeakerTailReports : std::max(speaker_tail - 1, 0);
        tail = speaks || moves ? kTailReports : std::max(tail - 1, 0);
        // Silence is not sent: the pad's radio and battery are for the buttons then.
        if (tail > 0 || speaker_tail > 0) {
            const auto report = reports.next(frames, speaker_tail > 0);
            if (SDL_hid_write(device, report.data(), report.size()) < 0) {
                if (++failures >= kWriteFailures) {
                    note(std::string("Bluetooth, the pad takes no sound; plain rumble: ") + SDL_GetError());
                    break;
                }
            } else {
                failures = 0;
            }
        }
        due += DualSenseReports::kPeriodNs;
        const std::uint64_t now = SDL_GetTicksNS();
        if (due > now) {
            SDL_DelayNS(due - now);
        } else if (now - due > 4 * DualSenseReports::kPeriodNs) {
            due = now;  // too late to catch up
        }
    }
    SDL_hid_close(device);
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_NORMAL);
}

#ifdef __PROSPERO__
void DualSenseOutput::play_console(const Target& target) {
    const auto note = [this](std::string text, bool warn) {
        if (warn) {
            SH_LOG_WARN(INPUT, "DualSense: %s", text.c_str());
        } else {
            SH_LOG_INFO(INPUT, "DualSense: %s", text.c_str());
        }
        const std::lock_guard<std::mutex> lock(mutex_);
        note_ = std::move(text);
    };
    const auto refused = [&note](const char* what, int code) {
        char text[96];
        std::snprintf(text, sizeof text, "the console %s: 0x%08x", what, static_cast<unsigned>(code));
        note(text, true);
    };

    int user = -1;  // the pad driver's path (tools/ps5-deps/sdl/SDL_ps5joystick.c)
    if (std::sscanf(target.path.c_str(), "ps5-user:%d", &user) != 1) {
        note("the pad names no user of the console; its speaker stays silent", true);
        return;
    }
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    (void)sceAudioOutInit();  // an error when the game's own output has done it already

    std::array<PadFrame, kConsoleGrain> frames;
    alignas(64) std::array<std::int16_t, kConsoleGrain * 2> samples;
    constexpr std::uint64_t kGrainNs = SDL_NS_PER_SECOND * kConsoleGrain / kUsbRate;
    bool opened = false;
    int told = 0;  // the last refusal logged: the console is asked again and again, a rest or its menus may be why
    // Between two tries no sound is taken from the room for the pad.
    for (; !changed(target); link_.store(Link::None, std::memory_order_release), wait(target, kConsoleRetryMs)) {
        std::size_t channels = 1;
        int port = sceAudioOutOpen(user, kPadSpeakerPort, 0, kConsoleGrain, kUsbRate, kFormatMono16);
        if (port < 0) {
            channels = 2;
            port = sceAudioOutOpen(user, kPadSpeakerPort, 0, kConsoleGrain, kUsbRate, kFormatStereo16);
        }
        if (port < 0) {
            if (told != port) {
                refused("gives no output for the pad's speaker", port);
                told = port;
            }
            continue;
        }
        if (!opened) {
            note(channels == 1 ? "the console's output for the pad's speaker"
                               : "the console's output for the pad's speaker, in stereo", false);
            opened = true;
        }
        linked_serial_.store(target.serial, std::memory_order_relaxed);
        open_link(Link::SpeakerOnly, true);

        int failures = 0;
        std::uint64_t due = SDL_GetTicksNS();
        while (failures < kWriteFailures && !changed(target)) {
            render(frames.data(), kConsoleGrain, kUsbRate);
            std::size_t at = 0;
            for (const PadFrame& f : frames) {
                const auto sample = static_cast<std::int16_t>(std::clamp(f.speaker, -1.0f, 1.0f) * 32767.0f);
                for (std::size_t c = 0; c < channels; ++c) {
                    samples[at++] = sample;
                }
            }
            const int result = sceAudioOutOutput(port, samples.data());
            failures = result < 0 ? failures + 1 : 0;
            if (failures == kWriteFailures && told != result) {
                refused("stopped the pad's speaker", result);
                told = result;
            }
            // The output paces this thread; one that returns at once must not make it spin.
            due += kGrainNs;
            const std::uint64_t now = SDL_GetTicksNS();
            if (due > now + 4 * kGrainNs) {
                SDL_DelayNS(kGrainNs);
            } else if (now > due) {
                due = now;
            }
        }
        sceAudioOutClose(port);
    }
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_NORMAL);
}
#endif

}  // namespace sh::audio
