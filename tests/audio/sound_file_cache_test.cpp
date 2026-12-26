// SPDX-License-Identifier: GPL-3.0-or-later
// The sound files of the mods (AudioEngine::play_file): the recent ones stay decoded, the oldest go once they are too
// large together, and a file that cannot be read plays nothing.

#include "engine/audio/engine.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include "framework/sh_test.h"

#ifndef SH_PROJECT_ROOT
#define SH_PROJECT_ROOT "."
#endif

namespace fs = std::filesystem;

namespace {

// A mono 16-bit WAV of `samples` zeros; the file is sparse, so a long one costs no disk.
void write_wav(const fs::path& path, std::uint32_t samples) {
    const std::uint32_t bytes = samples * 2;
    std::string h = "RIFF";
    const auto put = [&h](std::uint32_t v, int size) {
        for (int i = 0; i < size; ++i) h.push_back(static_cast<char>(v >> (8 * i)));
    };
    put(36 + bytes, 4);
    h += "WAVEfmt ";
    put(16, 4);
    put(1, 2);
    put(1, 2);
    put(44100, 4);
    put(88200, 4);
    put(2, 2);
    put(16, 2);
    h += "data";
    put(bytes, 4);
    std::ofstream(path, std::ios::binary) << h;
    fs::resize_file(path, 44 + static_cast<std::uintmax_t>(bytes));
}

}  // namespace

SH_TEST(audio_sound_files_stay_decoded_until_they_are_too_many) {
    const fs::path root = fs::path(SH_PROJECT_ROOT) / ".tmp" / "sound_file_cache";
    fs::remove_all(root);
    fs::create_directories(root);
    const fs::path small = root / "small.wav", large = root / "large.wav";
    write_wav(small, 1000);
    write_wav(large, (32u << 20) + 1);

    sh::audio::AudioEngine engine;
    const auto play = [&engine](const fs::path& path) { return engine.play_file(path, 1, 0x3FFF, 0x3FFF, 0.0f, false); };
    SH_CHECK(!play(root / "none.wav"));
    SH_CHECK(!play(root));
    SH_CHECK(play(small));
    fs::remove(small);
    SH_CHECK(play(small));
    SH_CHECK(play(large));
    fs::remove(large);
    SH_CHECK(!play(small));
    SH_CHECK(play(large));
    SH_CHECK(engine.files_started() == 4);
    fs::remove_all(root);
}
