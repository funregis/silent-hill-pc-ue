// SPDX-License-Identifier: GPL-3.0-or-later
//
// The voice chat of a multiplayer session (docs/coop/api.md, section 4): the microphone
// through SDL's audio recording, 20 ms frames of mono 16 kHz Opus over the session's unreliable channel, and for
// each partner a jitter buffer, a decoder (which conceals a lost frame) and a queue the game's mixer plays from
// (engine/audio/engine.h, set_extra_mix). The microphone opens only in a session and only when coop_voice says so;
// on Android the RECORD_AUDIO permission is asked then, and not before.
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_system.h>
#include <SDL3/SDL_timer.h>
#include <opus.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <sstream>

#include "engine/app/pc_paths.h"
#include "engine/audio/engine.h"
#include "engine/config/pc_config.h"
#include "engine/coop/comms_link.h"
#include "engine/debug/overlay/debug_overlay.h"
#include "engine/input/input_actions.h"
#include "engine/log/sh_log.h"
#include "features/coop/coop_comms.h"
#include "features/coop/coop_comms_parts.h"
#include "features/coop/coop_session.h"
#include "features/coop/coop_split.h"
#include "i18n/localization.h"
#include "input/pad.h"
#include "input/pc_actions.h"
#include "net/protocol/messages.h"
#include "net/session/net_session.h"

namespace sh::features::coop {

namespace {

constexpr int kRate = 16000;     // Opus at 16 kHz: speech, and little for a phone to encode
constexpr int kFrame = 320;      // 20 ms
constexpr int kOutRate = 44100;  // the game's mixer
constexpr int kBitrate = 16000;  // bits per second: speech stays clear, and it is all a voice needs
constexpr int kExpectedLoss = 10;  // percent of packets the encoder prepares for (its copy of the frame before)
constexpr int kHoldFrames = 25;  // voice activation stays open 500 ms after the last loud frame: speech is not chopped
constexpr int kTalkTail = 5;     // push to talk sends 100 ms more after the key is let go
constexpr int kMaxBacklog = 5;   // frames of the microphone kept after a stall (a map load); older ones are dropped
constexpr std::size_t kQueued = 3 * 882;   // 60 ms decoded ahead of the mixer
// A frame that has not come is concealed only when less than one mixer period (1024 frames) is left: concealed as
// soon as the queue is below kQueued, its turn would pass before it can arrive and about half of a steady stream
// would be thrown away as late.
constexpr std::size_t kConcealBelow = 1024;
constexpr std::uint64_t kTalkingMs = 300;  // a partner counts as talking this long after his last loud frame
constexpr float kHeardDb = -50.0f;
constexpr float kTestDb = -12.0f;
constexpr double kPi = 3.14159265358979323846;
constexpr std::uint64_t kMeterLeaseMs = 1500;  // the settings' microphone test keeps it open this long after a read
constexpr std::uint64_t kLevelStaleMs = 300;   // no frame for this long: the meter falls to silence

enum Mode { kOff = 0, kActivation = 1, kPushToTalk = 2 };
enum class Permission : int { Unknown, Asked, Granted, Denied };

struct Speaker {
    JitterBuffer jitter;
    OpusDecoder* decoder = nullptr;
    Resampler resampler{kRate, kOutRate};
    std::deque<std::int16_t> out;  // mono at 44.1 kHz; guarded by State::mix
    float gain = 1.0f;             // guarded by State::mix
    std::uint64_t heard_ms = 0;
    std::uint64_t packets = 0, decoded = 0, concealed = 0;
    std::atomic<std::uint64_t> played{0};

    ~Speaker() {
        if (decoder != nullptr) opus_decoder_destroy(decoder);
    }
};

struct State {
    bool attached = false;
    // The microphone.
    SDL_AudioStream* mic = nullptr;
    bool own_audio = false;  // SDL's audio was started here for the microphone
    int mic_mode = -1;       // the setting the microphone was opened for
    std::string mic_device;
    bool mic_failed = false;
    std::atomic<int> permission{static_cast<int>(Permission::Unknown)};
    OpusEncoder* encoder = nullptr;
    VoiceGate gate;
    std::uint16_t sequence = 0;
    bool sending = false;
    int tail = 0;
    std::uint64_t sent = 0, captured = 0;
    // The microphone on/off key: its state last frame, the key's presses seen, and the mode it turns back on.
    bool mute_key_was = false;
    std::uint32_t mute_presses = 0;
    int mode_before_off = 1;
    // The settings' microphone test: the level of the last frame, whether voice activation was open, and until when
    // something reads them.
    float level_db = -96.0f;
    bool level_open = false;
    std::uint64_t level_ms = 0, meter_until_ms = 0;
    // coop_voice_test: a tone in place of the microphone.
    std::uint64_t test_until_ms = 0, test_clock_ms = 0;
    double test_phase = 0.0;
    // The partners.
    std::mutex mix;
    std::map<int, std::unique_ptr<Speaker>> speakers;
    std::map<std::string, VoicePrefs> prefs;
    bool prefs_loaded = false;
};

State& st() {
    // Never destroyed: the audio device's thread may still mix (mix_partners) while the program exits.
    static State* s = new State;
    return *s;
}

// The session's clock (coop_session.cpp): voice_frame's `now` and the times kept here must agree.
std::uint64_t now_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

std::string prefs_path() {
    char path[1024];
    PcPaths_ExeFile(path, sizeof(path), "coop_voices.txt");
    return path;
}

void load_prefs() {
    State& s = st();
    if (s.prefs_loaded) return;
    s.prefs_loaded = true;
    std::ifstream in(prefs_path(), std::ios::binary);
    if (!in) return;
    std::stringstream text;
    text << in.rdbuf();
    s.prefs = parse_voice_prefs(text.str());
}

void save_prefs() {
    std::ofstream out(prefs_path(), std::ios::binary | std::ios::trunc);
    if (!out) {
        SH_LOG_WARN(GAME, "[COOP] voice: cannot write %s", prefs_path().c_str());
        return;
    }
    out << format_voice_prefs(st().prefs);
}

// The device's thread: every partner's queue into the block, at his volume.
void mix_partners(std::int16_t* out, std::uint32_t frames) {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.mix);
    for (auto& [index, sp] : s.speakers) {
        const std::size_t n = std::min<std::size_t>(frames, sp->out.size());
        for (std::size_t k = 0; k < n; ++k) {
            const auto v = static_cast<std::int32_t>(std::lround(sp->out[k] * sp->gain));
            for (int c = 0; c < 2; ++c) {
                std::int16_t& o = out[2 * k + static_cast<std::size_t>(c)];
                o = static_cast<std::int16_t>(std::clamp(o + v, -32768, 32767));
            }
        }
        sp->out.erase(sp->out.begin(), sp->out.begin() + static_cast<std::ptrdiff_t>(n));
        sp->played += n;
    }
}

int mode() { return std::clamp(sh::config::settings().coopVoice, 0, 2); }

void close_mic() {
    State& s = st();
    if (s.mic != nullptr) {
        SDL_DestroyAudioStream(s.mic);
        s.mic = nullptr;
    }
    if (s.own_audio) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        s.own_audio = false;
    }
    if (s.encoder != nullptr) {
        opus_encoder_destroy(s.encoder);
        s.encoder = nullptr;
    }
    s.gate.close();
    s.tail = 0;
}

#if defined(SDL_PLATFORM_ANDROID)
void on_permission(void* /*userdata*/, const char* /*permission*/, bool granted) {
    st().permission = static_cast<int>(granted ? Permission::Granted : Permission::Denied);
}
#endif

// False while Android has not answered yet.
bool permission_ready() {
#if defined(SDL_PLATFORM_ANDROID)
    State& s = st();
    const auto p = static_cast<Permission>(s.permission.load());
    if (p == Permission::Unknown) {
        s.permission = static_cast<int>(Permission::Asked);
        if (!SDL_RequestAndroidPermission("android.permission.RECORD_AUDIO", &on_permission, nullptr)) {
            s.permission = static_cast<int>(Permission::Denied);
        }
        return false;
    }
    return p != Permission::Asked;
#else
    return true;
#endif
}

SDL_AudioDeviceID chosen_device(const std::string& name) {
    if (name.empty()) return SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    int count = 0;
    SDL_AudioDeviceID* ids = SDL_GetAudioRecordingDevices(&count);
    SDL_AudioDeviceID found = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    for (int i = 0; ids != nullptr && i < count; ++i) {
        const char* n = SDL_GetAudioDeviceName(ids[i]);
        if (n != nullptr && name == n) found = ids[i];
    }
    if (found == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) {
        SH_LOG_WARN(GAME, "[COOP] voice: no microphone named \"%s\": the default one", name.c_str());
    }
    SDL_free(ids);
    return found;
}

// The microphone as the settings want it: opened, closed, or opened again on another device.
void follow_settings() {
    State& s = st();
    const int m = mode();
    const std::string device = sh::config::settings().coopVoiceDevice;
    if (m != s.mic_mode || device != s.mic_device) {
        close_mic();
        s.mic_mode = m;
        s.mic_device = device;
        s.mic_failed = false;
        if (s.sending) {
            net::Voice end;
            end.player = static_cast<std::uint8_t>(session().local_index());
            end.voice_sequence = s.sequence++;
            end.last = true;
            session().send_voice(end);
            s.sending = false;
        }
    }
    s.gate.set(static_cast<float>(sh::config::settings().coopVoiceThreshold), kHoldFrames);
    // With the voice off the microphone opens only for the settings' test, and closes after it.
    const bool metering = now_ms() < s.meter_until_ms;
    if (m == kOff && !metering) {
        if (s.mic != nullptr) {
            close_mic();
            SH_LOG_INFO(GAME, "[COOP] voice: microphone test over");
        }
        return;
    }
    if (s.mic != nullptr || s.mic_failed || !permission_ready()) return;
    if (static_cast<Permission>(s.permission.load()) == Permission::Denied) {
        SH_LOG_INFO(GAME, "[COOP] voice: no permission to record: voice is off");
        s.mic_failed = true;
        return;
    }
    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            SH_LOG_INFO(GAME, "[COOP] voice: no audio (%s): voice is off", SDL_GetError());
            s.mic_failed = true;
            return;
        }
        s.own_audio = true;
    }
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, kRate};
    s.mic = SDL_OpenAudioDeviceStream(chosen_device(device), &spec, nullptr, nullptr);
    if (s.mic == nullptr) {
        SH_LOG_INFO(GAME, "[COOP] voice: no microphone (%s): voice is off", SDL_GetError());
        close_mic();
        s.mic_failed = true;
        return;
    }
    SDL_ResumeAudioStreamDevice(s.mic);
    SH_LOG_INFO(GAME, "[COOP] voice: microphone %s, %s", device.empty() ? "(default)" : device.c_str(),
                m == kActivation   ? "voice activation"
                : m == kPushToTalk ? "push to talk"
                                   : "only the microphone test");
}

bool talk_held() {
    const sh::config::Settings& c = sh::config::settings();
    const char* key = c.keyCoopTalk;
    if (!sh::input::keyboard_taken() && !sh::input::is_unbound(key)) {
        if (SDL_strncasecmp(key, "Mouse", 5) == 0 && key[5] >= '1' && key[5] <= '5' && key[6] == '\0') {
            if ((SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MASK(key[5] - '0')) != 0) return true;
        } else {
            const SDL_Scancode sc = SDL_GetScancodeFromName(key);
            int n = 0;
            const bool* keys = SDL_GetKeyboardState(&n);
            if (sc != SDL_SCANCODE_UNKNOWN && keys != nullptr && sc < n && keys[sc]) return true;
        }
    }
    if (!sh::input::is_unbound(c.padCoopTalk)) {
        const int bind = sh::input::lookup_controller_bind(c.padCoopTalk, -1);
        if (bind >= 0 && sh::input::controller_bind_held(bind)) return true;
    }
    return (PcActions_TouchActions() >> static_cast<int>(sh::input::Action::CoopTalk) & 1u) != 0;
}

// The microphone on/off key went down since the last frame (a tap shorter than a frame counts too).
bool mute_pressed() {
    State& s = st();
    const sh::config::Settings& c = sh::config::settings();
    bool down = false, tapped = false;
    if (!sh::input::keyboard_taken() && !sh::input::is_unbound(c.keyCoopMute)) {
        const SDL_Scancode sc = SDL_GetScancodeFromName(c.keyCoopMute);
        int n = 0;
        const bool* keys = SDL_GetKeyboardState(&n);
        down = sc != SDL_SCANCODE_UNKNOWN && keys != nullptr && sc < n && keys[sc];
        const std::uint32_t presses = sh::input::key_presses(sc);
        tapped = presses != s.mute_presses && !down;
        s.mute_presses = presses;
    }
    if (!sh::input::is_unbound(c.padCoopMute)) {
        const int bind = sh::input::lookup_controller_bind(c.padCoopMute, -1);
        down = down || (bind >= 0 && sh::input::controller_bind_held(bind));
    }
    const bool pressed = (down && !s.mute_key_was) || tapped;
    s.mute_key_was = down;
    return pressed;
}

// The key switches coop_voice itself, so Options and Multiplayer > Settings show the same state and it is kept.
void toggle_microphone() {
    State& s = st();
    sh::config::Settings& c = sh::config::settings();
    if (mode() != kOff) {
        s.mode_before_off = mode();
        c.coopVoice = kOff;
    } else {
        c.coopVoice = s.mode_before_off;
    }
    static constexpr const char* kNames[] = {"off", "activation", "push_to_talk"};
    sh::config::save_value("coop_voice", kNames[mode()]);
    const std::string line = sh::i18n::ui_text(mode() != kOff ? "ui.coop.voice.mic_on" : "ui.coop.voice.mic_off");
    sh::debug::show_toast(line.c_str(), sh::debug::ToastKind::Info);
}

void send_frame(std::span<const std::int16_t> pcm) {
    State& s = st();
    if (s.encoder == nullptr) {
        int error = 0;
        s.encoder = opus_encoder_create(kRate, 1, OPUS_APPLICATION_VOIP, &error);
        if (s.encoder == nullptr) {
            SH_LOG_WARN(GAME, "[COOP] voice: no Opus encoder (%s)", opus_strerror(error));
            return;
        }
        opus_encoder_ctl(s.encoder, OPUS_SET_BITRATE(kBitrate));
        opus_encoder_ctl(s.encoder, OPUS_SET_COMPLEXITY(5));
        opus_encoder_ctl(s.encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
        // Each packet carries a coarse copy of the frame before it: one lost on the way (a relay, a phone's
        // network) is restored from the next instead of being guessed.
        opus_encoder_ctl(s.encoder, OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(s.encoder, OPUS_SET_PACKET_LOSS_PERC(kExpectedLoss));
    }
    std::uint8_t packet[net::kVoiceMax];
    const opus_int32 bytes =
        opus_encode(s.encoder, pcm.data(), kFrame, packet, static_cast<opus_int32>(sizeof(packet)));
    if (bytes <= 0) return;
    net::Voice v;
    v.player = static_cast<std::uint8_t>(session().local_index());
    v.voice_sequence = s.sequence++;
    v.opus.assign(packet, packet + bytes);
    session().send_voice(v);
    s.sending = true;
    ++s.sent;
}

void end_run() {
    State& s = st();
    if (!s.sending) return;
    net::Voice v;
    v.player = static_cast<std::uint8_t>(session().local_index());
    v.voice_sequence = s.sequence++;
    v.last = true;
    session().send_voice(v);
    s.sending = false;
}

// One frame of the microphone (or of the test tone, which always goes out).
void take_frame(std::span<const std::int16_t> pcm, bool test) {
    State& s = st();
    ++s.captured;
    bool out = test;
    const int m = mode();
    const bool loud = s.gate.frame(pcm);
    s.level_db = VoiceGate::level_db(pcm);
    s.level_open = loud;
    s.level_ms = now_ms();
    // Outside a session only the test reads the microphone.
    if (!s.attached) return;
    if (m == kActivation) {
        out = loud || out;
    } else if (m == kPushToTalk) {
        if (talk_held()) {
            s.tail = kTalkTail;
        } else if (s.tail > 0) {
            --s.tail;
        }
        out = s.tail > 0 || out;
    }
    if (out) {
        send_frame(pcm);
    } else {
        end_run();
    }
}

void capture() {
    State& s = st();
    if (s.mic == nullptr) return;
    constexpr int kBytes = kFrame * static_cast<int>(sizeof(std::int16_t));
    int available = SDL_GetAudioStreamAvailable(s.mic);
    std::int16_t pcm[kFrame];
    while (available > kMaxBacklog * kBytes) {
        if (SDL_GetAudioStreamData(s.mic, pcm, kBytes) != kBytes) return;
        available -= kBytes;
    }
    while (available >= kBytes) {
        if (SDL_GetAudioStreamData(s.mic, pcm, kBytes) != kBytes) return;
        available -= kBytes;
        // The test tone stands in for the microphone: two streams under one sequence would scramble each other.
        if (s.test_until_ms != 0) {
            ++s.captured;
            continue;
        }
        take_frame(pcm, false);
    }
}

void test_tone(std::uint64_t now) {
    State& s = st();
    if (s.test_until_ms == 0) return;
    if (now >= s.test_until_ms) {
        s.test_until_ms = 0;
        end_run();
        SH_LOG_INFO(GAME, "[COOP] voice test: done, %llu frames sent", static_cast<unsigned long long>(s.sent));
        return;
    }
    // A tone that rises and falls like a voice, at the frames' own pace.
    const double amplitude = 32768.0 * std::pow(10.0, kTestDb / 20.0);
    while (s.test_clock_ms + 20 <= now) {
        s.test_clock_ms += 20;
        std::int16_t pcm[kFrame];
        for (int k = 0; k < kFrame; ++k) {
            const double t = static_cast<double>(s.test_clock_ms) / 1000.0;
            const double hz = 220.0 + 60.0 * std::sin(2.0 * kPi * 0.7 * t);
            s.test_phase += 2.0 * kPi * hz / kRate;
            pcm[k] = static_cast<std::int16_t>(amplitude * std::sin(s.test_phase));
        }
        take_frame(pcm, true);
    }
}

void decode(std::uint64_t now) {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.mix);
    for (auto& [index, sp] : s.speakers) {
        const PartnerVoice pv = partner_voice(session().name_of(index));
        sp->gain = pv.muted ? 0.0f : static_cast<float>(pv.volume) / 100.0f;
        while (sp->out.size() < kQueued) {
            JitterBuffer::Out o = sp->jitter.pop(sp->out.size() < kConcealBelow);
            if (o.kind == JitterBuffer::Kind::None) break;
            std::int16_t pcm[kFrame];
            int n = 0;
            if (o.kind == JitterBuffer::Kind::Packet) {
                n = opus_decode(sp->decoder, o.bytes.data(), static_cast<opus_int32>(o.bytes.size()), pcm, kFrame, 0);
            } else if (const std::vector<std::uint8_t>* next = sp->jitter.recovery()) {
                n = opus_decode(sp->decoder, next->data(), static_cast<opus_int32>(next->size()), pcm, kFrame, 1);
            } else {
                n = opus_decode(sp->decoder, nullptr, 0, pcm, kFrame, 0);
            }
            if (n <= 0) continue;
            ++(o.kind == JitterBuffer::Kind::Packet ? sp->decoded : sp->concealed);
            const std::span<const std::int16_t> frame(pcm, static_cast<std::size_t>(n));
            if (o.kind == JitterBuffer::Kind::Packet && VoiceGate::level_db(frame) >= kHeardDb) sp->heard_ms = now;
            std::vector<std::int16_t> up;
            up.reserve(static_cast<std::size_t>(n) * kOutRate / kRate + 2);
            sp->resampler.run(frame, up);
            sp->out.insert(sp->out.end(), up.begin(), up.end());
        }
    }
}

// Partners who left are let go.
void forget_gone() {
    State& s = st();
    const std::vector<int> here = session().partner_indices();
    std::lock_guard<std::mutex> lock(s.mix);
    for (auto it = s.speakers.begin(); it != s.speakers.end();) {
        if (std::find(here.begin(), here.end(), it->first) == here.end()) {
            it = s.speakers.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace

void voice_attach() {
    State& s = st();
    // Two players on one screen sit side by side.
    if (s.attached || split_role() != sh::coop::split::Role::None) return;
    s.attached = true;
    load_prefs();
    s.mic_mode = -1;
    s.sent = s.captured = 0;
    sh::audio::audio_engine().set_extra_mix(&mix_partners);
}

void voice_detach() {
    State& s = st();
    if (!s.attached) return;
    end_run();
    close_mic();
    s.mic_mode = -1;
    s.test_until_ms = 0;
    sh::audio::audio_engine().set_extra_mix(nullptr);
    {
        std::lock_guard<std::mutex> lock(s.mix);
        s.speakers.clear();
    }
    sh::coop::comms().talk_button = false;
    s.attached = false;
}

void voice_frame(std::uint64_t now) {
    State& s = st();
    if (!s.attached) return;
    if (mute_pressed()) toggle_microphone();
    follow_settings();
    sh::coop::comms().talk_button = mode() == kPushToTalk && !s.mic_failed;
    capture();
    test_tone(now);
    forget_gone();
    decode(now);
}

void voice_receive(int speaker, std::uint16_t sequence, bool last, std::vector<std::uint8_t> opus) {
    State& s = st();
    if (!s.attached) return;
    std::lock_guard<std::mutex> lock(s.mix);
    std::unique_ptr<Speaker>& sp = s.speakers[speaker];
    if (!sp) {
        sp = std::make_unique<Speaker>();
        int error = 0;
        sp->decoder = opus_decoder_create(kRate, 1, &error);
        if (sp->decoder == nullptr) {
            SH_LOG_WARN(GAME, "[COOP] voice: no Opus decoder (%s)", opus_strerror(error));
            s.speakers.erase(speaker);
            return;
        }
        SH_LOG_INFO(GAME, "[COOP] voice: hearing player %d", speaker);
    }
    ++sp->packets;
    sp->jitter.push(sequence, std::move(opus), last);
}

void voice_forget(int speaker) {
    State& s = st();
    std::lock_guard<std::mutex> lock(s.mix);
    s.speakers.erase(speaker);
}

bool voice_talking(int player) {
    State& s = st();
    if (!s.attached) return false;
    std::lock_guard<std::mutex> lock(s.mix);
    const auto it = s.speakers.find(player);
    return it != s.speakers.end() && it->second->heard_ms != 0 && now_ms() - it->second->heard_ms < kTalkingMs &&
           it->second->gain > 0.0f;
}

bool voice_transmitting() { return st().attached && st().sending; }

PartnerVoice partner_voice(const std::string& name) {
    load_prefs();
    const auto it = st().prefs.find(name);
    if (it == st().prefs.end()) return {};
    return {it->second.volume, it->second.muted};
}

void set_partner_voice(const std::string& name, const PartnerVoice& v) {
    if (name.empty()) return;
    load_prefs();
    VoicePrefs p;
    p.volume = std::clamp(v.volume, 0, kMaxVoiceVolume);
    p.muted = v.muted;
    if (p == VoicePrefs{}) {
        st().prefs.erase(name);
    } else {
        st().prefs[name] = p;
    }
    save_prefs();
}

std::string voice_describe() {
    State& s = st();
    static const char* const kModes[] = {"off", "voice activation", "push to talk"};
    char line[200];
    std::snprintf(line, sizeof(line), "\n  voice: %s, microphone %s, %llu frames taken, %llu sent%s", kModes[mode()],
                  s.mic != nullptr ? "open"
                  : s.mic_failed   ? "failed"
                                   : "closed",
                  static_cast<unsigned long long>(s.captured), static_cast<unsigned long long>(s.sent),
                  s.sending ? ", talking" : "");
    std::string out = line;
    std::lock_guard<std::mutex> lock(s.mix);
    for (const auto& [index, sp] : s.speakers) {
        std::snprintf(
            line, sizeof(line),
            "\n  voice of %d: %llu packets, %llu decoded, %llu concealed, %llu late, %llu dropped, %llu samples "
            "played, volume %d%%",
            index, static_cast<unsigned long long>(sp->packets), static_cast<unsigned long long>(sp->decoded),
            static_cast<unsigned long long>(sp->concealed), static_cast<unsigned long long>(sp->jitter.late()),
            static_cast<unsigned long long>(sp->jitter.dropped()), static_cast<unsigned long long>(sp->played.load()),
            static_cast<int>(std::lround(sp->gain * 100)));
        out += line;
    }
    return out;
}

MicMeter voice_meter() {
    State& s = st();
    const std::uint64_t now = now_ms();
    s.meter_until_ms = now + kMeterLeaseMs;
    // In a session the frame reads the microphone; outside one this read does.
    if (!s.attached) {
        follow_settings();
        capture();
    }
    MicMeter m;
    if (s.mic != nullptr) {
        m.state = "ok";
    } else if (s.mic_failed) {
        m.state = "failed";
    } else {
        m.state = static_cast<Permission>(s.permission.load()) == Permission::Asked ? "waiting" : "off";
    }
    if (s.mic != nullptr && now - s.level_ms < kLevelStaleMs) {
        m.level_db = s.level_db;
        m.open = s.level_open;
    }
    return m;
}

void voice_idle(std::uint64_t now) {
    State& s = st();
    if (s.attached || s.mic == nullptr || now < s.meter_until_ms) return;
    close_mic();
    s.mic_mode = -1;
    SH_LOG_INFO(GAME, "[COOP] voice: microphone test over");
}

// ---- the session's side -------------------------------------------------------------------------------------------

sh::coop::Api::MicLevel Session::mic_level() {
    const MicMeter m = voice_meter();
    MicLevel out;
    out.state = m.state;
    out.level_db = m.level_db;
    out.threshold_db = sh::config::settings().coopVoiceThreshold;
    out.open = m.open;
    return out;
}

void Session::take_voice(int peer, const net::Voice& v) {
    // A joiner speaks only for himself; the host passes each joiner's voice on to those he has no mesh link with.
    const int who = hosting_ || peer != 0 ? peer : v.player;
    if (hosting_) {
        net::Voice relayed = v;
        relayed.player = static_cast<std::uint8_t>(peer);
        net_->relay(peer, relayed, static_cast<std::uint32_t>(0));
    }
    if (who == local_index_ || partners_.count(who) == 0) return;
    voice_receive(who, v.voice_sequence, v.last, v.opus);
}

void Session::send_voice(const net::Voice& v) {
    if (net_) net_->send_own(v, 0);
}

// ---- console ------------------------------------------------------------------------------------------------------

void voice_test(double seconds) {
    State& s = st();
    s.test_until_ms = now_ms() + static_cast<std::uint64_t>(std::max(0.0, seconds) * 1000.0);
    s.test_clock_ms = now_ms();
    SH_LOG_INFO(GAME, "[COOP] voice test: a tone for %.1f s", seconds);
}

}  // namespace sh::features::coop
