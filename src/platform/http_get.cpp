// SPDX-License-Identifier: GPL-3.0-or-later
// The update check's GET on each system (http_get.h). Every variant returns within about the timeout, and cancel()
// from another thread ends a request under way at once: the game's exit waits for the check's thread.

#include "platform/http_get.h"

#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <string>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#include <winhttp.h>
#elif defined(__ANDROID__)
#include <SDL3/SDL.h>
#include <jni.h>
#else
#include <cerrno>
#include <cstring>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace sh::platform {
namespace {

using sh::update::Fetched;

// A release answer is a few kilobytes; anything far larger is not one.
constexpr std::size_t kMaxBody = 1u << 20;
constexpr const char* kAccept = "application/vnd.github+json";

#if defined(_WIN32)

std::wstring widen(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

Fetched failure(const char* step) {
    Fetched f;
    f.error = std::string(step) + " failed, error " + std::to_string(GetLastError());
    return f;
}

class WinHttpFetcher final : public sh::update::Fetcher {
public:
    Fetched get(const std::string& url, const std::string& user_agent, int timeout_ms) override {
        const std::wstring wurl = widen(url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
            Fetched f;
            f.error = "not an https URL";
            return f;
        }
        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.lpszExtraInfo != nullptr) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

        HINTERNET session = WinHttpOpen(widen(user_agent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (session == nullptr) return failure("WinHttpOpen");
        WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
        HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
        if (connection == nullptr) {
            Fetched f = failure("WinHttpConnect");
            WinHttpCloseHandle(session);
            return f;
        }
        HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        Fetched f;
        if (request == nullptr) {
            f = failure("WinHttpOpenRequest");
        } else {
            bool cancelled;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                cancelled = cancelled_;
                if (!cancelled) request_ = request;
            }
            if (cancelled) {
                WinHttpCloseHandle(request);
                f.error = "cancelled";
            } else {
                f = exchange(request);
                std::lock_guard<std::mutex> lock(mutex_);
                // A cancel closed it already.
                if (request_ != nullptr) WinHttpCloseHandle(request_);
                request_ = nullptr;
            }
        }
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return f;
    }

    // Closing the request handle from another thread ends a synchronous call on it.
    void cancel() override {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = true;
        if (request_ != nullptr) {
            WinHttpCloseHandle(request_);
            request_ = nullptr;
        }
    }

private:
    Fetched exchange(HINTERNET request) {
        const std::wstring header = L"Accept: " + widen(kAccept);
        if (!WinHttpSendRequest(request, header.c_str(), static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
            return failure("WinHttpSendRequest");
        }
        if (!WinHttpReceiveResponse(request, nullptr)) return failure("WinHttpReceiveResponse");
        DWORD status = 0;
        DWORD size = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
            return failure("WinHttpQueryHeaders");
        }
        Fetched f;
        char buffer[8192];
        for (;;) {
            DWORD got = 0;
            if (!WinHttpReadData(request, buffer, sizeof(buffer), &got)) return failure("WinHttpReadData");
            if (got == 0) break;
            f.body.append(buffer, got);
            if (f.body.size() > kMaxBody) {
                f.error = "answer too large";
                f.body.clear();
                return f;
            }
        }
        f.ok = true;
        f.status = static_cast<int>(status);
        return f;
    }

    std::mutex mutex_;
    HINTERNET request_ = nullptr;
    bool cancelled_ = false;
};

#elif defined(__ANDROID__)

// A pending Java exception as text, cleared.
std::string take_exception(JNIEnv* env, const char* step) {
    jthrowable thrown = env->ExceptionOccurred();
    env->ExceptionClear();
    std::string text = std::string(step) + " failed";
    if (thrown == nullptr) return text;
    jclass throwable = env->FindClass("java/lang/Throwable");
    jmethodID to_string = throwable ? env->GetMethodID(throwable, "toString", "()Ljava/lang/String;") : nullptr;
    jstring message = to_string ? static_cast<jstring>(env->CallObjectMethod(thrown, to_string)) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return text;
    }
    if (message != nullptr) {
        const char* chars = env->GetStringUTFChars(message, nullptr);
        if (chars != nullptr) {
            text += ": ";
            text += chars;
            env->ReleaseStringUTFChars(message, chars);
        }
    }
    return text;
}

class AndroidFetcher final : public sh::update::Fetcher {
public:
    Fetched get(const std::string& url, const std::string& user_agent, int timeout_ms) override {
        Fetched f;
        auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        if (env == nullptr) {
            f.error = "no JNI environment";
            return f;
        }
        if (env->PushLocalFrame(32) != JNI_OK) {
            f.error = take_exception(env, "PushLocalFrame");
            return f;
        }
        f = request(env, url, user_agent, timeout_ms);
        env->PopLocalFrame(nullptr);
        return f;
    }

    // HttpURLConnection.disconnect() from another thread ends a call blocked on the connection.
    void cancel() override {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = true;
        if (connection_ != nullptr) {
            auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
            if (env != nullptr) {
                env->CallVoidMethod(connection_, disconnect_);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
        }
    }

private:
    Fetched request(JNIEnv* env, const std::string& url, const std::string& user_agent, int timeout_ms) {
        Fetched f;
        jclass url_class = env->FindClass("java/net/URL");
        jclass http_class = env->FindClass("java/net/HttpURLConnection");
        jclass stream_class = env->FindClass("java/io/InputStream");
        if (url_class == nullptr || http_class == nullptr || stream_class == nullptr) {
            f.error = take_exception(env, "FindClass");
            return f;
        }
        jmethodID url_new = env->GetMethodID(url_class, "<init>", "(Ljava/lang/String;)V");
        jmethodID open = env->GetMethodID(url_class, "openConnection", "()Ljava/net/URLConnection;");
        jmethodID connect_timeout = env->GetMethodID(http_class, "setConnectTimeout", "(I)V");
        jmethodID read_timeout = env->GetMethodID(http_class, "setReadTimeout", "(I)V");
        jmethodID property =
            env->GetMethodID(http_class, "setRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V");
        jmethodID status_of = env->GetMethodID(http_class, "getResponseCode", "()I");
        jmethodID input = env->GetMethodID(http_class, "getInputStream", "()Ljava/io/InputStream;");
        jmethodID errors = env->GetMethodID(http_class, "getErrorStream", "()Ljava/io/InputStream;");
        jmethodID read = env->GetMethodID(stream_class, "read", "([B)I");
        jmethodID close = env->GetMethodID(stream_class, "close", "()V");
        disconnect_ = env->GetMethodID(http_class, "disconnect", "()V");
        if (env->ExceptionCheck() || !url_new || !open || !connect_timeout || !read_timeout || !property ||
            !status_of || !input || !errors || !read || !close || !disconnect_) {
            f.error = take_exception(env, "GetMethodID");
            return f;
        }

        jobject address = env->NewObject(url_class, url_new, env->NewStringUTF(url.c_str()));
        if (env->ExceptionCheck()) {
            f.error = take_exception(env, "URL");
            return f;
        }
        jobject connection = env->CallObjectMethod(address, open);
        if (env->ExceptionCheck() || connection == nullptr || !env->IsInstanceOf(connection, http_class)) {
            f.error = env->ExceptionCheck() ? take_exception(env, "openConnection") : "not an HTTP connection";
            return f;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (cancelled_) {
                f.error = "cancelled";
                return f;
            }
            connection_ = env->NewGlobalRef(connection);
        }
        env->CallVoidMethod(connection, connect_timeout, static_cast<jint>(timeout_ms));
        env->CallVoidMethod(connection, read_timeout, static_cast<jint>(timeout_ms));
        env->CallVoidMethod(connection, property, env->NewStringUTF("User-Agent"),
                            env->NewStringUTF(user_agent.c_str()));
        env->CallVoidMethod(connection, property, env->NewStringUTF("Accept"), env->NewStringUTF(kAccept));
        const jint status = env->CallIntMethod(connection, status_of);
        if (env->ExceptionCheck()) {
            f.error = take_exception(env, "getResponseCode");
        } else {
            jobject stream = env->CallObjectMethod(connection, status < 400 ? input : errors);
            if (env->ExceptionCheck()) env->ExceptionClear();
            jbyteArray buffer = env->NewByteArray(8192);
            bool failed = false;
            while (stream != nullptr && buffer != nullptr) {
                const jint got = env->CallIntMethod(stream, read, buffer);
                if (env->ExceptionCheck()) {
                    f.error = take_exception(env, "read");
                    failed = true;
                    break;
                }
                if (got < 0) break;
                const std::size_t at = f.body.size();
                f.body.resize(at + static_cast<std::size_t>(got));
                env->GetByteArrayRegion(buffer, 0, got, reinterpret_cast<jbyte*>(f.body.data() + at));
                if (f.body.size() > kMaxBody) {
                    f.error = "answer too large";
                    failed = true;
                    break;
                }
            }
            if (stream != nullptr) {
                env->CallVoidMethod(stream, close);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            if (!failed) {
                f.ok = true;
                f.status = status;
            } else {
                f.body.clear();
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        env->CallVoidMethod(connection_, disconnect_);
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteGlobalRef(connection_);
        connection_ = nullptr;
        return f;
    }

    std::mutex mutex_;
    jobject connection_ = nullptr;
    jmethodID disconnect_ = nullptr;
    bool cancelled_ = false;
};

#elif defined(__PROSPERO__)

// PlayStation 5 homebrew: no curl program and nothing to update from.
class NoFetcher final : public sh::update::Fetcher {
public:
    Fetched get(const std::string&, const std::string&, int) override {
        Fetched f;
        f.error = "no network requests on this system";
        return f;
    }
    void cancel() override {}
};

#else

// The system's curl program: --write-out appends the HTTP status on a line of its own after the body.
class CurlFetcher final : public sh::update::Fetcher {
public:
    Fetched get(const std::string& url, const std::string& user_agent, int timeout_ms) override {
        Fetched f;
        int fds[2];
        if (pipe(fds) != 0) {
            f.error = std::string("pipe: ") + std::strerror(errno);
            return f;
        }
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
        posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addclose(&actions, fds[1]);

        const std::string seconds = std::to_string((timeout_ms + 999) / 1000);
        const std::string accept = std::string("Accept: ") + kAccept;
        const std::string size = std::to_string(kMaxBody);
        const char* argv[] = {"curl",
                              "--silent",
                              "--location",
                              "--proto",
                              "=https",
                              "--proto-redir",
                              "=https",
                              "--max-time",
                              seconds.c_str(),
                              "--max-filesize",
                              size.c_str(),
                              "--user-agent",
                              user_agent.c_str(),
                              "--header",
                              accept.c_str(),
                              "--write-out",
                              "\n%{http_code}",
                              "--url",
                              url.c_str(),
                              nullptr};
        int spawned = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (cancelled_) {
                spawned = ECANCELED;
            } else {
                pid_t pid = -1;
                spawned = posix_spawnp(&pid, "curl", &actions, nullptr, const_cast<char* const*>(argv), environ);
                if (spawned == 0) pid_ = pid;
            }
        }
        posix_spawn_file_actions_destroy(&actions);
        close(fds[1]);
        if (spawned != 0) {
            close(fds[0]);
            f.error = spawned == ENOENT ? "no curl program" : std::string("curl: ") + std::strerror(spawned);
            return f;
        }

        std::string out;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms + 2000);
        bool late = false;
        for (;;) {
            pollfd p{fds[0], POLLIN, 0};
            const int ready = poll(&p, 1, 100);
            if (ready < 0 && errno != EINTR) break;
            if (ready > 0) {
                char buffer[8192];
                const ssize_t got = read(fds[0], buffer, sizeof(buffer));
                if (got < 0 && errno == EINTR) continue;
                if (got <= 0) break;
                out.append(buffer, static_cast<std::size_t>(got));
                if (out.size() > kMaxBody + 16) {
                    late = true;
                    break;
                }
            }
            if (std::chrono::steady_clock::now() > deadline) {
                late = true;
                break;
            }
        }
        close(fds[0]);
        pid_t pid;
        {
            // Taken under the lock, so a cancel cannot signal a process id that was already reaped.
            std::lock_guard<std::mutex> lock(mutex_);
            pid = pid_;
            pid_ = -1;
            if (late || cancelled_) kill(pid, SIGKILL);
        }
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        bool cancelled;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cancelled = cancelled_;
        }
        if (cancelled) {
            f.error = "cancelled";
        } else if (late) {
            f.error = "curl did not finish in time";
        } else if (!WIFEXITED(status)) {
            f.error = "curl was stopped";
        } else if (WEXITSTATUS(status) == 127) {
            f.error = "no curl program";
        } else if (WEXITSTATUS(status) != 0) {
            // curl's exit codes: 6 the host was not resolved, 7 no connection, 28 the time ran out.
            f.error = "curl exit code " + std::to_string(WEXITSTATUS(status));
        } else {
            const std::size_t line = out.rfind('\n');
            if (line == std::string::npos) {
                f.error = "no status from curl";
            } else {
                f.status = std::atoi(out.c_str() + line + 1);
                out.resize(line);
                f.body = std::move(out);
                f.ok = f.status != 0;
                if (!f.ok) f.error = "no HTTP answer";
            }
        }
        return f;
    }

    void cancel() override {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = true;
        if (pid_ > 0) kill(pid_, SIGKILL);
    }

private:
    std::mutex mutex_;
    pid_t pid_ = -1;
    bool cancelled_ = false;
};

#endif

}  // namespace

std::unique_ptr<sh::update::Fetcher> make_http_fetcher() {
#if defined(_WIN32)
    return std::make_unique<WinHttpFetcher>();
#elif defined(__ANDROID__)
    return std::make_unique<AndroidFetcher>();
#elif defined(__PROSPERO__)
    return std::make_unique<NoFetcher>();
#else
    return std::make_unique<CurlFetcher>();
#endif
}

}  // namespace sh::platform
