// Runs another engine as a separate program and talks to it, for the tools.
// Windows only.
#pragma once

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// One engine, running as a separate program. We write to its input and read
// its output through two pipes.
// ---------------------------------------------------------------------------
class EngineProcess {
    using Clock = std::chrono::steady_clock;

public:
    EngineProcess() = default;
    EngineProcess(const EngineProcess&) = delete;
    EngineProcess& operator=(const EngineProcess&) = delete;
    ~EngineProcess() { quit(); }

    bool start(const std::string& path) {
        // Windows looks for a bare file name in odd places (the match tool's
        // own folder first), so turn it into a full path from the current folder.
        char fullPath[MAX_PATH];
        if (GetFullPathNameA(path.c_str(), MAX_PATH, fullPath, nullptr) == 0)
            return false;

        // Pipes whose child ends the engine inherits; our ends stay private.
        SECURITY_ATTRIBUTES inherit{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
        HANDLE outRead = nullptr, outWrite = nullptr, inRead = nullptr, inWrite = nullptr;
        if (!CreatePipe(&outRead, &outWrite, &inherit, 0) || !CreatePipe(&inRead, &inWrite, &inherit, 0))
            return false;
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = inRead;
        startup.hStdOutput = outWrite;
        startup.hStdError = outWrite;
        PROCESS_INFORMATION info{};
        std::string commandLine = std::string("\"") + fullPath + "\"";
        const bool ok = CreateProcessA(nullptr, commandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                       nullptr, nullptr, &startup, &info);
        CloseHandle(outWrite);  // the engine has its own copies of these two
        CloseHandle(inRead);
        if (!ok) {
            CloseHandle(outRead);
            CloseHandle(inWrite);
            return false;
        }
        CloseHandle(info.hThread);
        process = info.hProcess;
        fromEngine = outRead;
        toEngine = inWrite;
        return true;
    }

    void send(const std::string& line) {
        const std::string text = line + "\n";
        DWORD written = 0;
        WriteFile(toEngine, text.data(), DWORD(text.size()), &written, nullptr);
    }

    // The next line the engine writes, waiting at most timeoutMs. False if
    // none came in time, or the engine has exited.
    bool read_line(std::string& line, int timeoutMs) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
        while (true) {
            const std::size_t newline = buffer.find('\n');
            if (newline != std::string::npos) {
                line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                return true;
            }
            DWORD available = 0;
            if (!PeekNamedPipe(fromEngine, nullptr, 0, nullptr, &available, nullptr))
                return false;  // the pipe is closed: the engine has exited
            if (available > 0) {
                char chunk[4096];
                DWORD got = 0;
                if (!ReadFile(fromEngine, chunk, std::min<DWORD>(available, sizeof(chunk)), &got, nullptr))
                    return false;
                buffer.append(chunk, got);
            } else if (Clock::now() >= deadline) {
                return false;
            } else {
                Sleep(1);
            }
        }
    }

    // Reads lines until one starts with `prefix`.
    bool wait_for(const std::string& prefix, int timeoutMs) {
        std::string line;
        while (read_line(line, timeoutMs))
            if (line.rfind(prefix, 0) == 0)
                return true;
        return false;
    }

    // How the program ended, if it did: "" while it's running, otherwise
    // Windows' code (c0000005: it touched memory it shouldn't have; c00000fd:
    // it ran out of stack).
    std::string how_it_ended() {
        DWORD code = 0;
        if (!process || WaitForSingleObject(process, 1000) != WAIT_OBJECT_0 || !GetExitCodeProcess(process, &code)) return "";
        char text[16];
        std::snprintf(text, sizeof text, "%08lx", code);
        return text;
    }

    void quit() {
        if (!process)
            return;
        send("quit");
        if (WaitForSingleObject(process, 2000) != WAIT_OBJECT_0)
            TerminateProcess(process, 1);
        CloseHandle(process);
        CloseHandle(fromEngine);
        CloseHandle(toEngine);
        process = fromEngine = toEngine = nullptr;
    }

private:
    HANDLE process = nullptr, fromEngine = nullptr, toEngine = nullptr;
    std::string buffer;  // output read but not yet split into lines
};

// Starts an engine, checks it speaks UCI, and sets its options.
inline bool start_engine(EngineProcess& engine, const std::string& path, const std::vector<std::string>& options) {
    if (!engine.start(path))
        return false;
    engine.send("uci");
    if (!engine.wait_for("uciok", 60000))  // (on a busy computer, starting can take a while)
        return false;
    for (const std::string& option : options) {
        const std::size_t eq = option.find('=');
        engine.send("setoption name " + option.substr(0, eq) + " value " + option.substr(eq + 1));
    }
    engine.send("isready");
    return engine.wait_for("readyok", 60000);
}
