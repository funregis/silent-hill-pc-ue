// SPDX-License-Identifier: GPL-3.0-or-later
//
// Work done on a worker thread ahead of its first use: a map's area files read and parsed while its load screen
// runs, the pictures of the cells next to the player decoded before the cell is drawn, instead of on the frame that
// first needs them. The thread that needs the result takes it; work that no worker has begun yet runs right there,
// work that is running is waited for, so what it gets is what doing the work at that moment would have given. Only
// pure work runs on a worker (reading a file, parsing or decoding bytes): the caller keeps its own state on its own
// thread and puts the result there when it takes it.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sh {

// Runs `work` on one of a few worker threads that wait for work for the rest of the process, in the order given;
// `urgent` work (something on the screen waits for it) goes before all that is not.
void run_in_background(std::function<void()> work, bool urgent = false);
// How many threads that is on this machine.
unsigned background_threads();

// The whole file at `path` (a full path); nullopt when it cannot be opened.
std::optional<std::vector<std::uint8_t>> read_whole_file(const std::string& path);

template <typename T>
class BackgroundTask {
public:
    using Work = std::function<std::optional<T>()>;

    // Runs `work` on a worker. `key` tells what it was made from (a file's full path), for the caller to compare.
    // Work whose task was let go before a worker began it is never done: a map left behind has hundreds of pictures
    // waiting, and each would still take its memory and its time.
    static std::shared_ptr<BackgroundTask> start(Work work, std::string key = {}, bool urgent = false) {
        auto task = std::shared_ptr<BackgroundTask>(new BackgroundTask(std::move(work), std::move(key)));
        post(task, urgent);
        return task;
    }

    // Puts a task that no worker has begun yet before the work that is not urgent: something on the screen now waits
    // for what was started ahead of its use.
    static void hurry(const std::shared_ptr<BackgroundTask>& task) {
        post(task, true);
    }

    // Reads the file at `path` (a full path, also the key) and parses its bytes with `parse`; the result is empty
    // when the file cannot be read.
    static std::shared_ptr<BackgroundTask> read(std::string path,
                                                std::function<T(std::span<const std::uint8_t>)> parse) {
        return start(
            [path, parse = std::move(parse)]() -> std::optional<T> {
                std::optional<std::vector<std::uint8_t>> bytes = read_whole_file(path);
                if (!bytes) return std::nullopt;
                return parse(*bytes);
            },
            path);
    }

    const std::string& key() const { return key_; }

    // Whether the work is done, so that take() returns at once. Never waits.
    bool ready() {
        std::lock_guard<std::mutex> lock(mutex_);
        return done_;
    }

    // The result (empty when the work had none). Blocks until it is there; it is handed out once.
    std::optional<T> take() {
        run();
        std::unique_lock<std::mutex> lock(mutex_);
        finished_.wait(lock, [this] { return done_; });
        return std::move(result_);
    }

private:
    static void post(const std::shared_ptr<BackgroundTask>& task, bool urgent) {
        run_in_background(
            [waiting = std::weak_ptr<BackgroundTask>(task)] {
                if (const std::shared_ptr<BackgroundTask> wanted = waiting.lock()) wanted->run();
            },
            urgent);
    }

    BackgroundTask(Work work, std::string key) : work_(std::move(work)), key_(std::move(key)) {}

    void run() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (started_) return;
            started_ = true;
        }
        // Without memory for it the work has no result, as with a file that cannot be read: on a worker the failure
        // would end the game.
        std::optional<T> result;
        try {
            result = work_();
        } catch (const std::bad_alloc&) {
            result.reset();
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            result_ = std::move(result);
            work_ = nullptr;
            done_ = true;
        }
        finished_.notify_all();
    }

    Work work_;
    const std::string key_;
    std::mutex mutex_;
    std::condition_variable finished_;
    bool started_ = false;
    bool done_ = false;
    std::optional<T> result_;
};

}  // namespace sh
