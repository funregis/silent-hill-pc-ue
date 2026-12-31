// SPDX-License-Identifier: GPL-3.0-or-later
//
// The early reads of a map's area files (formats/common/background_read.h): what take() hands out is the parse of the
// file as it was read, whether a worker got to it first or the taking thread ran it itself; a missing file is
// nullopt; many reads at once all finish.

#include "framework/sh_test.h"

#include "formats/common/background_read.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#ifndef SH_PROJECT_ROOT
#define SH_PROJECT_ROOT "."
#endif

namespace fs = std::filesystem;

namespace {

struct Scratch {
    fs::path root;

    explicit Scratch(const char* name) : root(fs::path(SH_PROJECT_ROOT) / ".tmp" / "background_read" / name) {
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    std::string write(const char* name, const std::string& text) const {
        const fs::path p = root / name;
        std::ofstream(p, std::ios::binary) << text;
        return p.string();
    }
};

std::size_t sum(std::span<const std::uint8_t> bytes) {
    std::size_t s = 0;
    for (std::uint8_t b : bytes) s += b;
    return s;
}

}  // namespace

SH_TEST(background_read_gives_the_parse_of_the_file) {
    Scratch scratch("parse");
    const std::string text(200000, 'a');
    const std::string path = scratch.write("area.glb", text);
    auto read = sh::BackgroundTask<std::size_t>::read(path, sum);
    SH_CHECK(read->key() == path);
    const std::optional<std::size_t> got = read->take();
    SH_CHECK(got.has_value() && *got == text.size() * static_cast<std::size_t>('a'));
}

SH_TEST(background_read_of_a_missing_file_is_empty) {
    Scratch scratch("missing");
    std::atomic<int> parsed{0};
    auto read = sh::BackgroundTask<int>::read((scratch.root / "none.glb").string(), [&](std::span<const std::uint8_t>) {
        ++parsed;
        return 1;
    });
    SH_CHECK(!read->take().has_value());
    SH_CHECK(parsed.load() == 0);
}

SH_TEST(background_reads_all_finish_and_parse_once) {
    Scratch scratch("many");
    std::atomic<int> parses{0};
    std::vector<std::shared_ptr<sh::BackgroundTask<std::size_t>>> reads;
    for (int i = 0; i < 12; ++i) {
        const std::string path = scratch.write(("f" + std::to_string(i)).c_str(), std::string(1000 + i, 'b'));
        reads.push_back(sh::BackgroundTask<std::size_t>::read(path, [&](std::span<const std::uint8_t> bytes) {
            ++parses;
            return bytes.size();
        }));
    }
    // Taken in reverse: the last ones are usually not begun yet and run on this thread.
    for (int i = 11; i >= 0; --i) {
        const std::optional<std::size_t> got = reads[static_cast<std::size_t>(i)]->take();
        SH_CHECK(got.has_value() && *got == static_cast<std::size_t>(1000 + i));
    }
    SH_CHECK(parses.load() == 12);
}

SH_TEST(read_whole_file_reads_every_byte) {
    Scratch scratch("whole");
    std::string text;
    for (int i = 0; i < 70000; ++i) text.push_back(static_cast<char>(i * 7));
    const std::optional<std::vector<std::uint8_t>> bytes = sh::read_whole_file(scratch.write("x.bin", text));
    SH_CHECK(bytes && bytes->size() == text.size() &&
             std::equal(bytes->begin(), bytes->end(), text.begin(),
                        [](std::uint8_t a, char b) { return a == static_cast<std::uint8_t>(b); }));
    SH_CHECK(!sh::read_whole_file((scratch.root / "none").string()));
}

// What waits behind other work goes first once it is hurried, and is still done once.
SH_TEST(background_task_hurried_runs_before_the_queue) {
    std::atomic<bool> open{false};
    std::vector<std::shared_ptr<sh::BackgroundTask<int>>> holding, queued;
    for (unsigned i = 0; i < sh::background_threads(); ++i) {
        holding.push_back(sh::BackgroundTask<int>::start([&open]() -> std::optional<int> {
            while (!open) std::this_thread::yield();
            return 0;
        }));
    }
    std::atomic<int> order{0};
    for (int i = 0; i < 64; ++i) {
        queued.push_back(sh::BackgroundTask<int>::start([&order]() -> std::optional<int> {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return ++order;
        }));
    }
    const auto last = sh::BackgroundTask<int>::start([&order]() -> std::optional<int> { return ++order; });
    sh::BackgroundTask<int>::hurry(last);
    open = true;
    while (!last->ready()) std::this_thread::yield();
    SH_CHECK(last->take().value_or(99) <= 32);
    for (const auto& task : queued) SH_CHECK(task->take().has_value());
    for (const auto& task : holding) SH_CHECK(task->take().has_value());
    SH_CHECK(order.load() == 65);
}

SH_TEST(background_task_hands_out_its_result_once) {
    auto task = sh::BackgroundTask<std::string>::start([] { return std::optional<std::string>("decoded"); }, "key");
    SH_CHECK(task->key() == "key");
    const std::optional<std::string> first = task->take();
    SH_CHECK(first && *first == "decoded");
    auto empty = sh::BackgroundTask<int>::start([] { return std::optional<int>(); });
    SH_CHECK(!empty->take().has_value());
}

// A map left behind: what no worker had begun is never done, and what the work held is let go.
SH_TEST(background_task_let_go_before_its_turn_is_not_done) {
    std::atomic<bool> open{false};
    std::vector<std::shared_ptr<sh::BackgroundTask<int>>> holding, dropped;
    for (unsigned i = 0; i < sh::background_threads(); ++i) {
        holding.push_back(sh::BackgroundTask<int>::start([&open]() -> std::optional<int> {
            while (!open) std::this_thread::yield();
            return 0;
        }));
    }
    const auto picture = std::make_shared<int>(1);
    std::atomic<int> done{0};
    for (int i = 0; i < 16; ++i) {
        dropped.push_back(sh::BackgroundTask<int>::start([&done, picture]() -> std::optional<int> { return ++done; }));
    }
    SH_CHECK(picture.use_count() == 17);
    dropped.clear();
    SH_CHECK(picture.use_count() == 1);
    open = true;
    const auto after = sh::BackgroundTask<int>::start([] { return std::optional<int>(1); });
    while (!after->ready()) std::this_thread::yield();
    for (const auto& task : holding) SH_CHECK(task->take().has_value());
    SH_CHECK(done.load() == 0);
}
