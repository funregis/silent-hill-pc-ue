// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/app/partner_process.h"

#include <cerrno>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif !defined(__ANDROID__) && !defined(__PROSPERO__)
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char** environ;
#endif

namespace sh::app {

namespace {

std::string& data_dir() {
    static std::string dir;
    return dir;
}

#ifdef _WIN32

HANDLE g_game = nullptr;

// One argument as the C runtime's parser takes it back: quoted, with the backslashes before a quote doubled.
std::wstring quoted(const std::wstring& text) {
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : text) {
        if (c == L'"') out.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        out.push_back(c);
    }
    out.append(slashes, L'\\');
    return out + L"\"";
}

// The data folder comes from argv, which is in the process's code page.
std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    const int size = static_cast<int>(text.size());
    std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_ACP, 0, text.data(), size, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.data(), size, out.data(), static_cast<int>(out.size()));
    return out;
}

#elif !defined(__ANDROID__) && !defined(__PROSPERO__)

pid_t g_game = 0;

std::string own_executable() {
#ifdef __APPLE__
    char path[4096];
    std::uint32_t size = sizeof(path);
    return _NSGetExecutablePath(path, &size) == 0 ? std::string(path) : std::string();
#else
    return "/proc/self/exe";
#endif
}

#endif

}  // namespace

void set_partner_data_dir(const std::string& dir) { data_dir() = dir; }

#ifdef _WIN32

Result<void> start_partner_game(const std::string& start) {
    std::wstring exe(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (n == 0 || n >= exe.size()) return Result<void>::fail("cannot find the executable");
    exe.resize(n);
    std::wstring command = quoted(exe) + L" --split-partner " + quoted(wide(start));
    if (!data_dir().empty()) command += L" --data-dir " + quoted(wide(data_dir()));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return Result<void>::fail("the second game does not start (error " + std::to_string(GetLastError()) + ")");
    }
    CloseHandle(pi.hThread);
    if (g_game != nullptr) CloseHandle(g_game);
    g_game = pi.hProcess;
    return Result<void>::ok();
}

bool partner_game_running() { return g_game != nullptr && WaitForSingleObject(g_game, 0) == WAIT_TIMEOUT; }

#elif defined(__ANDROID__) || defined(__PROSPERO__)

Result<void> start_partner_game(const std::string&) { return Result<void>::fail("this device runs one game at a time"); }

bool partner_game_running() { return false; }

#else

Result<void> start_partner_game(const std::string& start) {
    const std::string exe = own_executable();
    std::vector<std::string> args = {exe, "--split-partner", start};
    if (!data_dir().empty()) args.insert(args.end(), {"--data-dir", data_dir()});
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (const int error = posix_spawn(&pid, exe.c_str(), nullptr, nullptr, argv.data(), environ); error != 0) {
        return Result<void>::fail(std::string("the second game does not start: ") + std::strerror(error));
    }
    g_game = pid;
    return Result<void>::ok();
}

bool partner_game_running() {
    if (g_game <= 0) return false;
    // Collects its exit, so an ended game does not stay a zombie that still answers.
    if (waitpid(g_game, nullptr, WNOHANG) == 0) return true;
    g_game = 0;
    return false;
}

#endif

}  // namespace sh::app
