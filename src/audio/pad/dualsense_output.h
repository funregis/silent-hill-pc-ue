// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The speaker and the actuators of a DualSense as outputs of the game's sound (engine/audio/pad_bus.h says which
// sounds). On a cable the pad is a sound device of four channels, the last two the actuators, and SDL plays it. Over
// Bluetooth it is no sound device: a thread writes the sound to it as output reports (engine/audio/pad_packet.h).
// On a PlayStation 5 the console has an output of its own for each player's pad; the speaker plays there and the motors
// stay SDL's rumble.
//
// The pad's own way in (buttons, light bar, plain rumble) stays SDL's; the rumble motors a DualSense imitates and its
// waveforms exclude each other, so while the waveforms play here the motors' levels are part of them.

#include <SDL3/SDL.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "engine/audio/pad_render.h"

namespace sh::audio {

class DualSenseOutput {
public:
    static DualSenseOutput& instance();
    static bool supports(SDL_Gamepad* pad);

    // What the game asks of the pad this frame.
    struct Frame {
        SDL_Gamepad* pad = nullptr;  // a pad supports() accepts; null: none
        SDL_JoystickID id = 0;
        std::uint8_t small_motor = 0, large_motor = 0;
        bool vibration = false;                // the game's Vibration option is on and not paused
        bool in_use = false;                   // the player holds the pad: sounds go to it
        float speaker = 0.0f, haptics = 0.0f;  // the settings, 0..1, 0 off
    };
    // Once a frame on the main thread. True while the actuators play here, so that the caller leaves the rumble alone.
    bool update(const Frame& frame);
    void shutdown();
    // One stroke of Harry's heart, on the main thread; nothing while no sound goes to the pad.
    void beat(const PadRoute& route);

    // For the console: what plays where; and a test tone, false when nothing plays it.
    std::string status() const;
    bool play_test();

private:
    enum class Link : int { None, SpeakerOnly, Full };
    struct Target {
        std::uint32_t serial = 0;  // moves with every change
        SDL_JoystickID id = 0;     // 0: nothing to play on
        bool bluetooth = false;
        std::string path;
    };

    DualSenseOutput();
    void aim(const Frame& frame);
    void run();
    bool changed(const Target& target);
    bool wait(const Target& target, int ms);  // false when the target changed meanwhile
    void play_usb(const Target& target);
    void play_bluetooth(const Target& target);
#ifdef __PROSPERO__
    void play_console(const Target& target);
#endif
    void render(PadFrame* out, std::uint32_t frames, double rate);
    void open_link(Link link, bool speaker_allowed);
    static void SDLCALL on_stream_wants(void* self, SDL_AudioStream* stream, int needed, int total);

    PadRenderer renderer_;
    std::thread thread_;

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    Target target_;
    bool stop_ = false;
    std::string note_ = "no DualSense";

    std::atomic<Link> link_{Link::None};
    std::atomic<std::uint32_t> linked_serial_{0};
    std::atomic<bool> speaker_allowed_{false};
    std::atomic<std::uint64_t> last_update_ms_{0};
    int stream_channels_ = 0;

    // The main thread's.
    bool started_ = false;
    std::uint32_t state_serial_ = 0;  // the link the pad's state was last sent for
    SDL_JoystickID state_id_ = 0;
    bool state_speaker_ = false;
    bool speaker_on_ = false, haptics_on_ = false;  // what the sounds of this frame go to
};

}  // namespace sh::audio
