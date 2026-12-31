// SPDX-License-Identifier: GPL-3.0-or-later
// The sound a DualSense plays itself: the rules (gamedata/config/pad_audio.json), the way from the mixer to the pad,
// the waveforms and the Bluetooth reports.

#include "engine/audio/engine.h"
#include "engine/audio/pad_bus.h"
#include "engine/audio/pad_packet.h"
#include "engine/audio/pad_render.h"
#include "engine/audio/sound_registry.h"
#include "engine/gameflow/flow_data.h"
#include "formats/common/json.h"

#include <opus.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "framework/sh_test.h"

namespace {

using namespace sh::audio;

std::string read_text(const std::string& relative) {
    std::ifstream in(std::string(SH_PROJECT_ROOT) + "/" + relative, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::shared_ptr<const std::vector<std::int16_t>> tone(double hz, double seconds, double level) {
    auto pcm = std::make_shared<std::vector<std::int16_t>>(static_cast<std::size_t>(seconds * 44100.0));
    for (std::size_t i = 0; i < pcm->size(); ++i) {
        (*pcm)[i] = static_cast<std::int16_t>(level * 32767.0 *
                                              std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / 44100.0));
    }
    return pcm;
}

double rms(const std::vector<PadFrame>& frames, float PadFrame::*part) {
    double sum = 0.0;
    for (const PadFrame& f : frames) {
        sum += static_cast<double>(f.*part) * (f.*part);
    }
    return std::sqrt(sum / static_cast<double>(frames.size()));
}

// A line as the game starts one: at full level, unpaused.
void start_line(AudioEngine& engine) {
    engine.set_voice_volume(0x7FFF, 0x7FFF);
    engine.set_voice_mix(true);
    engine.set_main_volume(127, 127);
    engine.voice_start_pcm(tone(440.0, 2.0, 0.4), 1, 44100, false);
    engine.voice_set_paused(false);
}

double peak(const std::vector<std::int16_t>& out) {
    int most = 0;
    for (const std::int16_t v : out) {
        most = std::max(most, std::abs(static_cast<int>(v)));
    }
    return most;
}

}  // namespace

SH_TEST(pad_audio_rules_name_sounds_of_the_game) {
    const auto rules = PadAudioRules::parse(read_text("gamedata/config/pad_audio.json"));
    SH_CHECK(static_cast<bool>(rules));
    if (!rules) return;
    const auto registry = sh::json::parse(read_text("gamedata/sounds/sounds.json"));
    SH_CHECK(static_cast<bool>(registry));
    const sh::json::Value* sounds = registry.value().find("sounds");
    for (const auto& [name, route] : rules.value().sounds) {
        SH_CHECK(sounds->find(name) != nullptr);
        SH_CHECK(route.any());
    }
    const PadRoutes routes(rules.value(),
                           [](std::string_view name) { return name == "radio_static_loop" ? 1323 : -1; });
    SH_CHECK(routes.effect(1323).speaker == kPadUnity && routes.effect(1323).room < kPadUnity);
    SH_CHECK(!routes.effect(1).any() && routes.effect(1).room == kPadUnity);
    SH_CHECK(routes.line(54).speaker > 0 && !routes.line(55).any());
    SH_CHECK(!PadAudioRules::parse(R"({"sounds": {"a": {"speaker": 300}}, "voice_lines": []})"));
    SH_CHECK(!PadAudioRules::parse(R"({"sounds": {}})"));
    for (const char* loud : {"handgun_shot", "shotgun_shot", "hunting_rifle_shot", "darkness_hum", "darkness_drone"}) {
        const PadRoutes one(rules.value(), [&](std::string_view name) { return name == loud ? 7 : -1; });
        SH_CHECK(one.effect(7).speaker > 0 && one.effect(7).haptic > 0);
    }
    SH_CHECK(routes.heartbeat().speaker > 0 && routes.heartbeat().haptic > 0);
    const auto quiet = PadAudioRules::parse(R"({"sounds": {}, "voice_lines": []})");
    SH_CHECK(quiet && !quiet.value().heartbeat.any() && !quiet.value().pickup.any());
    SH_CHECK(routes.pickup().speaker > 0 && routes.pickup().room < kPadUnity);
    SH_CHECK(!PadAudioRules::parse(R"({"sounds": {}, "voice_lines": [], "pickup": 1})"));
    SH_CHECK(!PadAudioRules::parse(R"({"sounds": {}, "voice_lines": [], "heartbeat": {"speaker": -1}})"));
}

SH_TEST(pad_audio_mod_sends_its_own_sounds) {
    namespace fs = std::filesystem;
    const fs::path mods = fs::temp_directory_path() / "sh_tests_pad_audio_mods";
    const auto write = [&](const char* path, const char* text) {
        fs::create_directories((mods / "whispers" / path).parent_path());
        std::ofstream(mods / "whispers" / path, std::ios::binary) << text;
    };
    fs::remove_all(mods);
    write("mod.json", R"({"id": "whispers", "version": "1.0.0", "gameplay": true})");
    std::ofstream(mods / "load_order.json") << R"({"format": 1, "mods": [{"id": "whispers", "enabled": true}]})";
    write("sounds/whispers.json", R"({"sounds": {"whispers_call": {"file": "sounds/call.wav"}}})");
    write("config/pad_audio.json", R"({"sounds": {"whispers_call": {"speaker": 50, "room": 25},
                                                  "radio_static_loop": {"speaker": 0}}})");
    const std::string gamedata = std::string(SH_PROJECT_ROOT) + "/gamedata";
    std::vector<std::string> warnings;
    const auto text = sh::gameflow::read_config_file(gamedata, mods, "pad_audio.json", nullptr, warnings);
    const auto rules = PadAudioRules::parse(text ? text.value() : "");
    SH_CHECK(warnings.empty());
    const auto registry = SoundRegistry::load(gamedata, mods, warnings);
    fs::remove_all(mods);
    SH_CHECK(rules && registry);
    if (!rules || !registry) return;
    const PadRoutes routes(rules.value(), [&](std::string_view name) {
        return name == "radio_static_loop" ? 1 : name == "handgun_shot" ? 2 : registry.value().id(name);
    });
    const int call = registry.value().id("whispers_call");
    SH_CHECK(call >= SoundRegistry::kFileIdFirst);
    SH_CHECK(routes.effect(call) == (PadRoute{kPadUnity / 2, kPadUnity / 4, 0}));
    // The game's own rules stay, with what the mod changes in them.
    SH_CHECK(routes.effect(1).speaker == 0 && routes.effect(1).haptic > 0);
    SH_CHECK(routes.effect(2).speaker > 0 && routes.line(54).speaker > 0 && routes.heartbeat().speaker > 0);
}

SH_TEST(pad_audio_mix_is_untouched_while_nothing_takes_it) {
    std::vector<std::int16_t> plain(2 * 8820), routed(2 * 8820);
    for (std::vector<std::int16_t>* out : {&plain, &routed}) {
        AudioEngine engine;
        if (out == &routed) engine.set_pad_route({256, 64, 128});
        start_line(engine);
        engine.render(out->data(), 8820);
        SH_CHECK(engine.pad_bus().queued() == 0);
    }
    SH_CHECK(peak(plain) > 1000 && plain == routed);
}

SH_TEST(pad_audio_mix_moves_a_routed_line) {
    std::vector<std::int16_t> plain(2 * 4410), routed(2 * 4410), felt(2 * 4410);
    AudioEngine a, b, c;
    start_line(a);
    a.render(plain.data(), 4410);
    // To the speaker: the room keeps a quarter.
    b.pad_bus().want(true, true);
    b.set_pad_route({256, 64, 128});
    start_line(b);
    b.set_pad_route({});
    b.render(routed.data(), 4410);
    SH_CHECK(std::fabs(peak(routed) / peak(plain) - 0.25) < 0.01);
    std::vector<PadBusFrame> bus(4410);
    SH_CHECK(b.pad_bus().pop(bus.data(), 4410) == 4410 && b.pad_bus().pop(bus.data(), 1) == 0);
    int speaker = 0, left = 0;
    for (const PadBusFrame& f : bus) {
        speaker = std::max(speaker, std::abs(static_cast<int>(f.speaker)));
        left = std::max(left, std::abs(static_cast<int>(f.left)));
    }
    SH_CHECK(std::fabs(speaker / peak(plain) - 1.0) < 0.01 && std::fabs(left / peak(plain) - 0.5) < 0.01);
    // Only felt: the room keeps it all and nothing goes to the speaker.
    c.pad_bus().want(false, true);
    c.set_pad_route({256, 64, 128});
    start_line(c);
    c.render(felt.data(), 4410);
    SH_CHECK(std::fabs(peak(felt) / peak(plain) - 1.0) < 0.01);
    SH_CHECK(c.pad_bus().pop(bus.data(), 4410) == 4410);
    SH_CHECK(std::all_of(bus.begin(), bus.end(), [](const PadBusFrame& f) { return f.speaker == 0; }));
}

SH_TEST(pad_audio_file_goes_to_the_side_it_comes_from) {
    FilePlayer files;
    files.play(tone(200.0, 1.0, 0.5), 1, 44100, 1.0, FilePlayer::kUnity, 0, false, 5, {0, 256, 256});
    std::vector<std::int32_t> left(4410), right(4410);
    std::vector<PadMix> pad(4410);
    files.mix(left.data(), right.data(), 4410, pad.data(), true);
    bool felt_left = false, felt_right = false;
    for (const PadMix& f : pad) {
        felt_left = felt_left || f.left != 0;
        felt_right = felt_right || f.right != 0;
    }
    SH_CHECK(felt_left && !felt_right);
}

SH_TEST(pad_audio_render_keeps_up_with_another_clock) {
    PadBus bus;
    bus.want(true, true);
    PadRenderer renderer(bus);
    const auto source = tone(440.0, 20.0, 0.5);
    std::vector<PadFrame> out, block(480);
    std::size_t fed = 0;
    double due = 0.0;
    int gaps = 0;
    // The mix comes in bursts of 1024 frames from a clock 0.2 % slow; the pad takes 10 ms blocks at 48 kHz.
    for (int b = 0; b < 1800; ++b) {
        due += 441.0 * 0.998;
        while (static_cast<double>(fed) < due) {
            std::vector<PadBusFrame> burst(1024);
            for (PadBusFrame& f : burst) f.speaker = (*source)[fed++ % source->size()];
            bus.push(burst.data(), 1024);
        }
        renderer.render(block.data(), 480, 48000.0);
        if (b > 100 && rms(block, &PadFrame::speaker) < 0.25) ++gaps;
        out.insert(out.end(), block.begin(), block.end());
    }
    SH_CHECK(gaps == 0);
    SH_CHECK(bus.queued() > 256 && bus.queued() < 6000);
    out.erase(out.begin(), out.begin() + 48000);
    SH_CHECK(std::fabs(rms(out, &PadFrame::speaker) - 0.3536) < 0.02);
}

SH_TEST(pad_audio_render_motors_and_levels) {
    PadBus bus;
    PadRenderer renderer(bus);
    std::vector<PadFrame> out(9600);
    renderer.render(out.data(), 9600, 48000.0);
    SH_CHECK(rms(out, &PadFrame::left) == 0.0 && rms(out, &PadFrame::speaker) == 0.0);
    renderer.set_motors(0, 255);
    renderer.render(out.data(), 9600, 48000.0);
    const double heavy_left = rms(out, &PadFrame::left), heavy_right = rms(out, &PadFrame::right);
    SH_CHECK(heavy_left > 0.4 && heavy_right > 0.3 && heavy_left > heavy_right);
    renderer.set_motors(1, 0);
    renderer.render(out.data(), 9600, 48000.0);
    renderer.render(out.data(), 9600, 48000.0);
    SH_CHECK(rms(out, &PadFrame::right) > rms(out, &PadFrame::left) && rms(out, &PadFrame::speaker) == 0.0);
    renderer.set_levels(1.0f, 0.0f);
    renderer.render(out.data(), 9600, 48000.0);
    SH_CHECK(rms(out, &PadFrame::right) == 0.0);
    renderer.set_levels(1.0f, 1.0f);
    renderer.set_motors(255, 255);
    renderer.play_test();
    out.resize(96000);
    renderer.render(out.data(), 96000, 48000.0);
    SH_CHECK(std::all_of(out.begin(), out.end(), [](const PadFrame& f) {
        return std::fabs(f.left) <= 1.0f && std::fabs(f.right) <= 1.0f && std::fabs(f.speaker) <= 1.0f;
    }));
    SH_CHECK(rms(out, &PadFrame::speaker) > 0.1);
}

SH_TEST(pad_audio_heartbeat) {
    PadBus bus;
    PadRenderer renderer(bus);
    std::vector<PadFrame> first(14400), second(14400), rest(48000), alone(14400);
    renderer.beat(1.0f, 1.0f);
    renderer.render(first.data(), 12000, 48000.0);
    // The game's second stroke, early or late: the heart keeps its own distance between its two sounds.
    renderer.beat(1.0f, 1.0f);
    renderer.render(first.data() + 12000, 2400, 48000.0);
    renderer.render(second.data(), 9600, 48000.0);
    renderer.beat(1.0f, 1.0f);
    renderer.render(second.data() + 9600, 4800, 48000.0);
    SH_CHECK(rms(first, &PadFrame::speaker) > 0.08 && rms(first, &PadFrame::left) > 0.08);
    SH_CHECK(rms(second, &PadFrame::speaker) > 0.05);
    SH_CHECK(rms(second, &PadFrame::speaker) < rms(first, &PadFrame::speaker));
    SH_CHECK(rms({first.begin() + 9600, first.end()}, &PadFrame::speaker) < 0.01);
    SH_CHECK(rms({second.begin() + 9600, second.end()}, &PadFrame::speaker) < 0.01);
    // A swell without an edge: it starts from silence and what the small speaker would tick with is not in it.
    SH_CHECK(std::fabs(first.front().speaker) < 0.01f);
    for (std::size_t i = 1; i < first.size(); ++i) {
        SH_CHECK(std::fabs(first[i].speaker - first[i - 1].speaker) < 0.06f);
        SH_CHECK(std::fabs(first[i].left - first[i - 1].left) < 0.02f);
    }
    // The next beat is the same again, and each part only plays where it is asked for.
    renderer.render(rest.data(), 48000, 48000.0);
    SH_CHECK(rms(rest, &PadFrame::speaker) < 0.001);
    renderer.beat(1.0f, 0.0f);
    renderer.render(alone.data(), 14400, 48000.0);
    SH_CHECK(std::fabs(rms(alone, &PadFrame::speaker) - rms(first, &PadFrame::speaker)) < 0.03);
    SH_CHECK(rms(alone, &PadFrame::left) == 0.0);
    // The light motor's buzz stays out of a stroke that is felt, and only of that one.
    renderer.render(rest.data(), 48000, 48000.0);
    std::vector<PadFrame> felt(9600), buzz(9600);
    renderer.set_motors(1, 0);
    renderer.beat(0.0f, 1.0f);
    renderer.render(felt.data(), 9600, 48000.0);
    SH_CHECK(std::fabs(rms(felt, &PadFrame::right) - rms(felt, &PadFrame::left)) < 0.001);
    renderer.render(rest.data(), 48000, 48000.0);
    renderer.render(buzz.data(), 9600, 48000.0);
    SH_CHECK(rms(buzz, &PadFrame::right) > 0.2);
}

SH_TEST(pad_audio_bluetooth_reports) {
    // The CRC-32 of the transport's header byte 0xA2 alone.
    const std::uint8_t empty[1] = {0};
    SH_CHECK(dualsense_report_crc(std::span(empty, 0)) == 0xEADA2D49u);

    DualSenseReports reports;
    std::vector<PadFrame> frames(DualSenseReports::kFrames);
    int error = 0;
    OpusDecoder* decoder = opus_decoder_create(48000, 2, &error);
    SH_CHECK(error == OPUS_OK);
    double phase = 0.0, heard = 0.0;
    for (int n = 0; n < 40; ++n) {
        for (PadFrame& f : frames) {
            f.speaker =
                static_cast<float>(0.5 * std::sin(phase += 2.0 * std::numbers::pi * 600.0 / DualSenseReports::kRate));
            f.left = 0.5f;
            f.right = -1.0f;
        }
        const auto report = reports.next(std::span<const PadFrame, DualSenseReports::kFrames>(frames), true);
        SH_CHECK(report.size() == 398 && report[0] == 0x36 && report[1] == ((n & 15) << 4));
        SH_CHECK(report[2] == 0x91 && report[3] == 7 && report[4] == 0xFE && report[10] == n);
        SH_CHECK(report[11] == 0x90 && report[12] == 63 && report[76] == 0x92 && report[77] == 64);
        SH_CHECK(static_cast<std::int8_t>(report[78]) == 64 && static_cast<std::int8_t>(report[79]) == -127);
        SH_CHECK(report[142] == 0x93 && report[143] == 200);
        const std::uint32_t crc = dualsense_report_crc(report.first(394));
        SH_CHECK(report[394] == (crc & 0xFF) && report[397] == (crc >> 24));
        std::vector<std::int16_t> pcm(2 * 480);
        SH_CHECK(opus_decode(decoder, report.data() + 144, 200, pcm.data(), 480, 0) == 480);
        if (n > 4) heard = std::max(heard, peak(pcm));
    }
    opus_decoder_destroy(decoder);
    SH_CHECK(heard > 14000 && heard < 19000);

    const auto felt = reports.next(std::span<const PadFrame, DualSenseReports::kFrames>(frames), false);
    SH_CHECK(felt.size() == 142 && felt[0] == 0x32 && felt[11] == 0x92 && felt[12] == 64);
    const std::uint32_t crc = dualsense_report_crc(felt.first(138));
    SH_CHECK(felt[138] == (crc & 0xFF) && felt[141] == (crc >> 24));
}

SH_TEST(pad_audio_state_of_the_pad) {
    const auto on = dualsense_audio_state(true);
    // Volume and path of the speaker; never the two bits that turn the actuators into plain motors.
    SH_CHECK(on[0] == 0xA0 && on[1] == 0xE0 && on[5] == 0x64 && on[7] == 0x30 && on[37] == 2);
    const auto off = dualsense_audio_state(false);
    SH_CHECK(off[0] == 0x80 && off[1] == 0x60 && off[7] == 0);
}
