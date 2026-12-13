// SPDX-License-Identifier: GPL-3.0-or-later
// Usage: viceasi_tests <scenario> <proxy> <second proxy> <test plugin> <plain plugin> <export list>
// Builds a fake game folder, then runs a copy of itself inside it as the "game".
#include <Windows.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        std::cout << "FAILED: " << what << std::endl;
        ++g_failures;
    }
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

fs::path ExePath() {
    wchar_t buffer[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    return buffer;
}

template <class Fn>
Fn Proc(HMODULE module, const char* name) {
    return reinterpret_cast<Fn>(GetProcAddress(module, name));
}

// ------------------------------------------------------------------ the "game"

void CheckVersionForwarding() {
    // These go through the static import table, which resolved to the proxy at process start.
    const wchar_t* file = L"kernel32.dll";
    DWORD unused = 0;
    const DWORD size = GetFileVersionInfoSizeW(file, &unused);
    Check(size > 0, "GetFileVersionInfoSizeW");
    std::vector<char> data(size + 1);
    Check(GetFileVersionInfoW(file, 0, size, data.data()) != FALSE, "GetFileVersionInfoW");
    void* value = nullptr;
    UINT length = 0;
    Check(VerQueryValueW(data.data(), L"\\", &value, &length) != FALSE && length == sizeof(VS_FIXEDFILEINFO),
          "VerQueryValueW");
    // Five arguments: the last one travels on the stack.
    std::vector<char> extended(GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, file, &unused) + 1);
    Check(GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, file, 0, static_cast<DWORD>(extended.size() - 1),
                                extended.data()) != FALSE,
          "GetFileVersionInfoExW");
}

void CheckWinmmForwarding(HMODULE proxy) {
    const auto devCaps = Proc<UINT (WINAPI*)(UINT*, UINT)>(proxy, "timeGetDevCaps");
    UINT caps[2]{};
    Check(devCaps && devCaps(caps, sizeof(caps)) == 0 && caps[0] >= 1, "timeGetDevCaps");
    const auto time = Proc<DWORD (WINAPI*)()>(proxy, "timeGetTime");
    Check(time && time() != 0, "timeGetTime");
}

void CheckDinputForwarding(HMODULE proxy) {
    const auto create = Proc<decltype(&DirectInput8Create)>(proxy, "DirectInput8Create");
    IDirectInput8W* input = nullptr;
    Check(create && SUCCEEDED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                                     reinterpret_cast<void**>(&input), nullptr)) && input,
          "DirectInput8Create");
    if (input) {
        input->Release();
    }
}

int RunGame(const std::wstring& proxyName, const std::wstring& secondName, const fs::path& exportList) {
    const fs::path dir = ExePath().parent_path();
    const HMODULE proxy = LoadLibraryW((dir / proxyName).c_str());
    Check(proxy != nullptr, "load proxy");
    if (!proxy) {
        return g_failures;
    }

    std::ifstream list(exportList);
    std::string line;
    int exports = 0;
    while (std::getline(list, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const int ordinal = std::stoi(line);
        const std::string name = line.substr(line.find(' ') + 1);
        const char* key = name == "-" ? MAKEINTRESOURCEA(ordinal) : name.c_str();
        Check(GetProcAddress(proxy, key) != nullptr, "proxy exports " + line);
        ++exports;
    }
    Check(exports > 0, "export list read");

    if (proxyName == L"version.dll") {
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(GetModuleHandleW(L"version.dll"), path, MAX_PATH);
        Check(fs::equivalent(path, dir / L"version.dll"), "static import resolved to the proxy");
        CheckVersionForwarding();
    } else if (proxyName == L"winmm.dll") {
        CheckWinmmForwarding(proxy);
    } else {
        CheckDinputForwarding(proxy);
    }

    Sleep(1500);  // let the loader thread finish
    // (The real dinput8.dll may already have pulled in a winmm.dll proxy by itself.)
    Check(LoadLibraryW((dir / secondName).c_str()) != nullptr, "load second proxy");
    Sleep(1000);
    return g_failures;
}

// ------------------------------------------------------------------ the harness

void Put(const fs::path& from, const fs::path& to) {
    fs::create_directories(to.parent_path());
    fs::copy_file(from, to, fs::copy_options::overwrite_existing);
}

int RunScenario(const std::wstring& scenario, const fs::path& proxy, const fs::path& second,
                const fs::path& plugin, const fs::path& plain, const fs::path& exportList) {
    const fs::path game = fs::temp_directory_path() /
        (L"viceasi_" + scenario + L"_" + std::to_wstring(GetCurrentProcessId()));
    fs::remove_all(game);

    Put(ExePath(), game / L"game.exe");
    Put(proxy, game / proxy.filename());
    Put(second, game / second.filename());
    if (scenario != L"empty") {
        // Copied out of alphabetical order on purpose.
        for (const wchar_t* name : { L"b.asi", L"a.asi", L"plugins/c.asi", L"plugins/A.asi",
                                     L"scripts/e.asi", L"scripts/d.asi" }) {
            Put(plugin, game / name);
        }
        Put(plain, game / L"scripts/plain.asi");
        std::ofstream(game / L"scripts/broken.asi") << "not a DLL";
        std::ofstream(game / L"scripts/readme.txt") << "ignored";
    }
    // The child inherits this: the loader logs to %LOCALAPPDATA%\ViceSuite\ViceASI, here inside the temp game.
    SetEnvironmentVariableW(L"LOCALAPPDATA", game.c_str());
    const fs::path logFile = game / L"ViceSuite" / L"ViceASI" / L"ViceASI.log";
    if (scenario != L"nolog") {
        fs::create_directories(logFile.parent_path());
        std::ofstream(logFile) << "stale line from the last run\n";
    }

    if (scenario == L"ini") {
        Put(plugin, game / L"chain/chain.dll");
        std::ofstream(game / L"ViceASI.ini")
            << "[General]\nPluginFolders=scripts, plugins ,missing\n[Chain]\nProxyDLL=chain\\chain.dll\n";
    } else if (scenario == L"nolog") {
        std::ofstream(game / L"ViceASI.ini") << "[General]\nEnableLog=0\n";
    } else if (scenario == L"chainload") {
        // The key ViceASI-Setup writes.
        Put(plugin, game / L"dinput8_orig.dll");
        std::ofstream(game / L"ViceASI.ini") << "[General]\nChainLoad=dinput8_orig.dll\n";
    }

    std::wstring command = L"\"" + (game / L"game.exe").wstring() + L"\" --game " +
        proxy.filename().wstring() + L" " + second.filename().wstring() + L" \"" + exportList.wstring() + L"\"";
    STARTUPINFOW startup{ sizeof(startup) };
    PROCESS_INFORMATION process{};
    Check(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, game.c_str(),
                         &startup, &process) != FALSE,
          "start game");
    if (!process.hProcess) {
        return g_failures;
    }
    const bool exited = WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0;
    Check(exited, "game exits without deadlocking");
    if (!exited) {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 5000);
    }
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    Check(code == 0, "game-side checks");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);

    // Root, then plugins, then scripts; alphabetical in each; "A.asi" duplicates "a.asi".
    const std::string expected = scenario == L"empty" ? ""
        : scenario == L"ini"
        ? "d.asi init\ne.asi init\nA.asi init\nc.asi init\n"
        : "a.asi init\nb.asi init\nc.asi init\nd.asi init\ne.asi init\n";
    const std::string events = ReadText(game / L"events.txt");
    Check(events == expected, "InitializeASI once each, in order. Got:\n" + events);

    const std::string log = ReadText(logFile);
    const auto logHas = [&](const std::string& text) {
        Check(log.find(text) != std::string::npos, "log contains '" + text + "'");
    };
    if (scenario == L"nolog") {
        Check(!fs::exists(logFile), "EnableLog=0 writes no log");
        Check(!fs::exists(game / L"ViceASI.log"), "nothing written beside the proxy");
    } else if (scenario == L"empty") {
        logHas("hint: no .asi plugins found. Put them in " + (game / L"plugins").string());
    } else {
        logHas("proxy: " + proxy.filename().string());
        Check(log.find("hint:") == std::string::npos, "no hint when plugins exist");
        logHas("InitializeASI: invoked");
        Check(log.find("stale line") == std::string::npos, "log starts fresh each run");
        logHas("plain.asi\n  InitializeASI: not exported");
        logHas("broken.asi (error 193)");
        logHas("skipped: another ViceASI proxy");
        if (scenario == L"ini") {
            logHas("chain: loaded");
            logHas("missing (not found)");
            logHas("done: 5 plugin(s) loaded");
        } else {
            if (scenario == L"chainload") {
                logHas("chain: loaded");
            }
            logHas("skipped duplicate: ");
            logHas("done: 6 plugin(s) loaded");
        }
    }
    if (g_failures) {
        std::cout << "--- ViceASI.log\n" << log << "--- kept: " << game.string() << std::endl;
    } else {
        std::error_code ec;
        fs::remove_all(game, ec);
    }
    return g_failures;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    int failures = 1;
    if (argc == 5 && std::wstring(argv[1]) == L"--game") {
        failures = RunGame(argv[2], argv[3], argv[4]);
    } else if (argc == 7) {
        failures = RunScenario(argv[1], argv[2], argv[3], argv[4], argv[5], argv[6]);
    }
    if (failures == 0) {
        std::cout << "ok" << std::endl;
    }
    return failures == 0 ? 0 : 1;
}
