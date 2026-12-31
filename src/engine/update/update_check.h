// SPDX-License-Identifier: GPL-3.0-or-later
// The update check (config.cfg check_updates, off by default): once per start, a background thread asks
// GitHub for the project's latest release and compares its tag with the engine version. A newer release is offered
// to the player on the title screen; anything else (no network, an error, an odd answer, the same or an older
// version) is one log line and nothing on screen.
//
// The engine holds the decision and the thread; the HTTP request itself is the platform's (Fetcher, implemented in
// src/platform/http_get.cpp), so this module has no network code and its tests need no network.
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "formats/common/status.h"

namespace sh::update {

// The latest published release: drafts and prereleases are not "latest", so GitHub leaves them out itself.
inline constexpr std::string_view kLatestReleaseUrl =
    "https://api.github.com/repos/keklick1337/silent-hill-pc/releases/latest";
// The page a found release is opened at must be the project's own, whatever the answer says.
inline constexpr std::string_view kReleasePagePrefix = "https://github.com/keklick1337/silent-hill-pc/releases/";
inline constexpr int kTimeoutMs = 15000;

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool operator==(const Version&) const = default;
};

// "1.4.10" or "v1.4.10": three decimal numbers, nothing after them (a prerelease suffix is not a version we offer).
std::optional<Version> parse_version(std::string_view text);
// Numeric order, component by component: 1.4.10 is newer than 1.4.9.
bool is_newer(const Version& candidate, const Version& current);
std::string to_string(const Version& version);

struct Release {
    std::string tag;  // "v1.4.4"
    std::string url;  // the release page
    Version version;
};

// The fields of a releases/latest answer: tag_name (a version) and html_url (a page of the project's releases).
Result<Release> parse_release(std::string_view json);

// "SilentHillPC/1.4.3": the only thing the request says about the player.
std::string user_agent(std::string_view version);

// One GET as the platform did it.
struct Fetched {
    bool ok = false;  // an answer came (any HTTP status)
    int status = 0;   // its HTTP status
    std::string body;
    std::string error;  // why there is no answer
};

class Fetcher {
public:
    virtual ~Fetcher() = default;
    // Blocks on the check's thread for at most about `timeout_ms`.
    virtual Fetched get(const std::string& url, const std::string& user_agent, int timeout_ms) = 0;
    // From another thread: get() returns soon, before or while it runs.
    virtual void cancel() = 0;
};

// What a check comes to, with the log line that says so.
struct Outcome {
    enum class Kind { Newer, NotNewer, Failed };
    Kind kind = Kind::Failed;
    Release release;   // Newer: the release to offer
    std::string line;  // the log line
};

Outcome evaluate(const Fetched& fetched, const Version& current);

class UpdateCheck {
public:
    UpdateCheck() = default;
    ~UpdateCheck() { stop(); }
    UpdateCheck(const UpdateCheck&) = delete;
    UpdateCheck& operator=(const UpdateCheck&) = delete;

    // Starts the one check of this run on its own thread; false when one was started before.
    bool start(std::unique_ptr<Fetcher> fetcher, Version current, std::string url = std::string(kLatestReleaseUrl));
    bool started() const { return started_; }
    // The check has ended (whatever it found).
    bool finished() const { return finished_.load(std::memory_order_acquire); }
    // The newer release, once, after the check found one.
    std::optional<Release> take_newer();
    // The check's log line, once it has ended (empty before, or when it was stopped).
    std::string line() const;
    // Cancels a running request and waits for the thread; nothing is reported after it.
    void stop();

private:
    void run(Version current, std::string url);

    std::unique_ptr<Fetcher> fetcher_;
    std::thread thread_;
    bool started_ = false;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> finished_{false};
    mutable std::mutex mutex_;
    std::optional<Release> newer_;
    std::string line_;
};

// The check of the running game.
UpdateCheck& update_check();

}  // namespace sh::update
