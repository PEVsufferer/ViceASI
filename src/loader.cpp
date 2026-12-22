// SPDX-License-Identifier: GPL-3.0-or-later
// ViceASI: a proxy DLL that forwards to the real System32 DLL and loads *.asi plugins.
#include <Windows.h>

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "pev_identity.hpp"
#include "vicesuite.h"

namespace fs = std::filesystem;

// ------------------------------------------------------------------ export forwarding

extern "C" FARPROC g_real[];  // defined in thunk.inc

namespace {

const char* const kExports[] = {
#include "exports.inc"
};

// Stands in for an export the real DLL on this Windows version doesn't have.
INT_PTR MissingExport() {
    SetLastError(ERROR_PROC_NOT_FOUND);
    // dinput8 returns HRESULTs, where 0 would read as success.
    return std::wstring_view(VICEASI_DLL) == L"dinput8.dll" ? static_cast<INT_PTR>(E_FAIL) : 0;
}

} // namespace

// Called from assembly on the first use of each export. Safe to race: every caller
// computes the same address.
extern "C" FARPROC ViceResolve(unsigned index) {
    wchar_t path[MAX_PATH + 32]{};
    const UINT length = GetSystemDirectoryW(path, MAX_PATH);
    FARPROC proc = nullptr;
    if (length != 0 && length < MAX_PATH && wcscat_s(path, L"\\" VICEASI_DLL) == 0) {
        if (const HMODULE real = LoadLibraryW(path)) {
            proc = GetProcAddress(real, kExports[index]);
        }
    }
    if (!proc) {
        return reinterpret_cast<FARPROC>(&MissingExport);
    }
    g_real[index] = proc;
    return proc;
}

// ------------------------------------------------------------------ plugin loading

namespace {

std::once_flag g_loadOnce;
HANDLE g_log = INVALID_HANDLE_VALUE;

std::string Utf8(const std::wstring& text) {
    const auto utf8 = fs::path(text).u8string();
    return std::string(utf8.begin(), utf8.end());
}

void Log(const std::wstring& line) {
    if (g_log != INVALID_HANDLE_VALUE) {
        // One unbuffered write per line: a crashing plugin leaves a trail, and with
        // FILE_APPEND_DATA two proxies can't overwrite each other's lines.
        const std::string text = Utf8(line) + "\r\n";
        DWORD written = 0;
        WriteFile(g_log, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    }
}

void CloseLog() {
    if (g_log != INVALID_HANDLE_VALUE) {
        CloseHandle(g_log);
        g_log = INVALID_HANDLE_VALUE;
    }
}

fs::path ModulePath(HMODULE module) {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length < buffer.size()) {
            buffer.resize(length);
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring ReadIni(const fs::path& ini, const wchar_t* section, const wchar_t* key, const wchar_t* fallback) {
    wchar_t value[1024]{};
    GetPrivateProfileStringW(section, key, fallback, value, static_cast<DWORD>(std::size(value)), ini.c_str());
    return value;
}

std::wstring Trim(const std::wstring& text) {
    const size_t first = text.find_first_not_of(L" \t\"");
    if (first == std::wstring::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(L" \t\"") - first + 1);
}

bool LessNoCase(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
}

struct NoCase {
    bool operator()(const std::wstring& a, const std::wstring& b) const { return LessNoCase(a, b); }
};

std::vector<fs::path> FindPlugins(const fs::path& folder) {
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code typeError;
        if (it->is_regular_file(typeError) &&
            CompareStringOrdinal(it->path().extension().c_str(), -1, L".asi", -1, TRUE) == CSTR_EQUAL) {
            found.push_back(it->path());
        }
    }
    std::sort(found.begin(), found.end(), [](const fs::path& a, const fs::path& b) {
        return LessNoCase(a.filename().wstring(), b.filename().wstring());
    });
    return found;
}

// LoadLibraryW without the system error dialog for broken or 32-bit DLLs.
// On failure, `error` holds the reason.
HMODULE LoadQuietly(const fs::path& path, DWORD& error) {
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &oldMode);
    const HMODULE module = LoadLibraryW(path.c_str());
    error = module ? ERROR_SUCCESS : GetLastError();
    SetThreadErrorMode(oldMode, nullptr);
    return module;
}

bool LoadPlugin(const fs::path& path) {
    DWORD error = 0;
    const HMODULE module = LoadQuietly(path, error);
    if (!module) {
        Log(L"failed: " + path.wstring() + L" (error " + std::to_wstring(error) + L")");
        return false;
    }
    Log(L"loaded: " + path.wstring());
    // Only InitializeASI. vise_plugin_init belongs to VISE.
    if (const auto initialize = reinterpret_cast<void (*)()>(GetProcAddress(module, "InitializeASI"))) {
        initialize();
        Log(L"  InitializeASI: invoked");
    } else {
        Log(L"  InitializeASI: not exported");
    }
    return true;
}

void LoadEverything(HMODULE self) {
    const fs::path selfPath = ModulePath(self);
    const fs::path dir = selfPath.parent_path();
    const fs::path ini = dir / L"ViceASI.ini";
    const bool logging = GetPrivateProfileIntW(L"General", L"EnableLog", 1, ini.c_str()) != 0;

    // With two proxies installed, only the first one in this process loads plugins.
    // The mutex handle stays open until process exit (so later proxies still see it),
    // and ownership is held until this proxy finishes logging so concurrent proxies
    // never interleave lines in ViceASI.log.
    const std::wstring mutexName = L"Local\\ViceASI-" + std::to_wstring(GetCurrentProcessId());
    const HANDLE mutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());  // handle kept until exit
    const bool another = mutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS;
    bool ownsMutex = mutex != nullptr && !another;
    if (another) {
        const DWORD wait = WaitForSingleObject(mutex, 30000);
        ownsMutex = (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED);
    }
    struct MutexReleaser {
        HANDLE handle;
        bool owned;
        MutexReleaser(HANDLE h, bool o) : handle(h), owned(o) {}
        ~MutexReleaser() {
            if (owned && handle) {
                ReleaseMutex(handle);
            }
        }
    } releaseGuard(mutex, ownsMutex);

    if (logging) {
        // %LOCALAPPDATA%\ViceSuite\ViceASI: the game folder may be read-only, and logs don't belong there.
        const fs::path logPath = vicesuite::DataDir(L"ViceASI") / L"ViceASI.log";
        if (!another) {
            DeleteFileW(logPath.c_str());  // each run starts a fresh log
        }
        g_log = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    struct LogCloser {
        ~LogCloser() { CloseLog(); }
    } closeLogGuard;

    Log(L"ViceASI " + fs::path(VICEASI_VERSION).wstring() + L" | proxy: " VICEASI_DLL L" | " + selfPath.wstring());
    Log(PEV_BANNER_W);
    if (another) {
        Log(L"skipped: another ViceASI proxy is already loading plugins");
        return;
    }

    // ProxyDLL is hand-written by users; ChainLoad is written by ViceASI-Setup.
    for (const std::wstring& setting : { ReadIni(ini, L"Chain", L"ProxyDLL", L""),
                                         ReadIni(ini, L"General", L"ChainLoad", L"") }) {
        const std::wstring chain = Trim(setting);
        if (chain.empty()) {
            continue;
        }
        const fs::path target = (dir / chain).lexically_normal();
        DWORD error = 0;
        if (LoadQuietly(target, error)) {
            Log(L"chain: loaded " + target.wstring());
        } else {
            Log(L"chain: failed " + target.wstring() + L" (error " + std::to_wstring(error) + L")");
        }
    }

    const std::wstring folders = ReadIni(ini, L"General", L"PluginFolders", L".,plugins,scripts");
    std::set<std::wstring, NoCase> seen;  // by file name: two copies of one mod must not both load
    size_t loaded = 0;
    size_t found = 0;
    for (size_t start = 0; start <= folders.size();) {
        const size_t comma = std::min(folders.find(L',', start), folders.size());
        const std::wstring entry = Trim(folders.substr(start, comma - start));
        start = comma + 1;
        if (entry.empty()) {
            continue;
        }
        const fs::path folder = (dir / entry).lexically_normal();
        std::error_code ec;
        const bool exists = fs::is_directory(folder, ec);
        Log(L"scan: " + folder.wstring() + (exists ? L"" : L" (not found)"));
        for (const fs::path& plugin : FindPlugins(folder)) {
            ++found;
            if (!seen.insert(plugin.filename().wstring()).second) {
                Log(L"skipped duplicate: " + plugin.wstring());
            } else if (LoadPlugin(plugin)) {
                ++loaded;
            }
        }
    }
    if (found == 0) {
        Log(L"hint: no .asi plugins found. Put them in " + (dir / L"plugins").wstring());
    }
    Log(L"done: " + std::to_wstring(loaded) + L" plugin(s) loaded");
}

// Runs after DllMain has returned and the loader lock is free.
DWORD WINAPI LoadThread(LPVOID self) {
    std::call_once(g_loadOnce, [self] {
        try {
            LoadEverything(static_cast<HMODULE>(self));
        } catch (const std::exception&) {
            // Never take the game down because of the loader.
        }
    });
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        (void)pev::AnchorIdentity();
        DisableThreadLibraryCalls(module);
        // Pin: we are never unloaded early, so there is nothing to tear down on detach.
        HMODULE pinned = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&LoadThread),
            &pinned);
        if (HANDLE thread = CreateThread(nullptr, 0, LoadThread, module, 0, nullptr)) {
            CloseHandle(thread);
        }
    }
    return TRUE;
}
