// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_core.hpp"

#include <Windows.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>

namespace fs = std::filesystem;

namespace viceasi {
namespace {

std::wstring Lower(std::wstring text) {
    for (wchar_t& c : text) {
        c = static_cast<wchar_t>(std::towlower(c));
    }
    return text;
}

bool SameName(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

Result Fail(const std::wstring& message) { return { false, message }; }

// Call right after the failed Win32 function, before anything else resets the error.
Result FailWin32(const std::wstring& action) {
    const DWORD error = GetLastError();
    std::wstring message = action + L" (Windows error " + std::to_wstring(error) + L").";
    if (error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION) {
        message += L" Close the game and check that you can write to this folder.";
    }
    return Fail(message);
}

bool IsFile(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

bool IsFolder(const std::wstring& path) {
    std::error_code ec;
    return !path.empty() && fs::is_directory(path, ec);
}

// -------------------------------------------------------------- runtime detection

constexpr std::wstring_view kKnownPrefixes[] = {
    L"game_scarlett_master.", L"victory", L"darner", L"orla", L"larp", L"leonida",
};
constexpr size_t kUnknown = std::size(kKnownPrefixes);

struct Candidate {
    size_t rank = kUnknown;
    int depth = 0;
    uintmax_t size = 0;
    fs::path path;
};

bool Better(const Candidate& a, const Candidate& b) {
    if (a.rank != b.rank) {
        return a.rank < b.rank;
    }
    if (a.rank != kUnknown && a.depth != b.depth) {
        return a.depth < b.depth;
    }
    return a.size > b.size;
}

bool IsHelperExe(const std::wstring& name) {  // lower case
    if (name.find(L"launcher") != std::wstring::npos) {
        return true;
    }
    for (const wchar_t* prefix : { L"unins", L"setup", L"dxwebsetup", L"quicksfv", L"viceasi" }) {
        if (name.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

void Search(const fs::path& folder, int depth, int maxDepth, Candidate& best) {
    std::error_code ec;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code entryError;
        if (it->is_directory(entryError)) {
            if (depth < maxDepth && !it->is_symlink(entryError)) {
                Search(it->path(), depth + 1, maxDepth, best);
            }
            continue;
        }
        const std::wstring name = Lower(it->path().filename().wstring());
        if (!name.ends_with(L".exe") || IsHelperExe(name)) {
            continue;
        }
        Candidate candidate{ kUnknown, depth, it->file_size(entryError), it->path() };
        if (entryError) {
            continue;
        }
        for (size_t i = 0; i < kUnknown; ++i) {
            if (name.starts_with(kKnownPrefixes[i])) {
                candidate.rank = i;
                break;
            }
        }
        if (best.path.empty() || Better(candidate, best)) {
            best = candidate;
        }
    }
}

RuntimeInfo ToInfo(const Candidate& best) {
    if (best.path.empty()) {
        return {};
    }
    return { true, best.path.parent_path().wstring(), best.path.filename().wstring() };
}

// -------------------------------------------------------------- proxy DLLs

bool IsProxyName(const std::wstring& name) {
    return SameName(name, L"dinput8.dll") || SameName(name, L"winmm.dll") || SameName(name, L"version.dll");
}

std::wstring BackupName(const std::wstring& proxyName) {
    return fs::path(proxyName).stem().wstring() + L"_orig.dll";
}

// One value from a version resource's string table, or "". key ends with its L'\0'.
std::wstring VersionString(std::wstring_view block, std::wstring_view key) {
    const size_t at = block.find(key);
    const size_t start = at == std::wstring_view::npos ? at : block.find_first_not_of(L'\0', at + key.size());
    if (start == std::wstring_view::npos) {
        return {};
    }
    return std::wstring(block.substr(start, block.find(L'\0', start) - start));  // skips alignment padding
}

// The FileVersion of a DLL whose ProductName is ViceASI; "" for anyone else's.
std::wstring ViceVersionResource(const fs::path& dll) {
    // Mapped as data only: none of the DLL's code runs.
    const HMODULE module = LoadLibraryExW(dll.c_str(), nullptr,
                                          LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) {
        return {};
    }
    std::wstring version;
    if (const HRSRC found = FindResourceW(module, MAKEINTRESOURCEW(1), RT_VERSION)) {
        const HGLOBAL loaded = LoadResource(module, found);
        const auto data = static_cast<const wchar_t*>(loaded ? LockResource(loaded) : nullptr);
        if (data) {
            const std::wstring_view text(data, SizeofResource(module, found) / sizeof(wchar_t));
            // "ViceASI (ViceSuite)" from 1.1 on; plain "ViceASI" for DLLs older Setups installed.
            const std::wstring product = VersionString(text, std::wstring_view(L"ProductName\0", 12));
            if (product == L"ViceASI" || product == L"ViceASI (ViceSuite)") {
                version = VersionString(text, std::wstring_view(L"FileVersion\0", 12));
                if (version.empty()) {
                    version = L"unknown";
                }
            }
        }
    }
    FreeLibrary(module);
    return version;
}

// v1.0.0 has no version resource; its mutex name is the fingerprint.
bool IsViceV100(const fs::path& dll) {
    std::error_code ec;
    if (fs::file_size(dll, ec) > 4 * 1024 * 1024 || ec) {
        return false;
    }
    std::ifstream in(dll, std::ios::binary);
    const std::string bytes{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    constexpr std::wstring_view marker = L"Local\\ViceASI-";
    return bytes.find(std::string_view(reinterpret_cast<const char*>(marker.data()),
                                       marker.size() * sizeof(wchar_t))) != std::string::npos;
}

fs::path ExeFolder() {
    std::wstring buffer(32768, L'\0');
    buffer.resize(GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size())));
    return fs::path(buffer).parent_path();
}

std::wstring ReadChain(const fs::path& ini) {
    wchar_t value[1024]{};
    GetPrivateProfileStringW(L"General", L"ChainLoad", L"", value, static_cast<DWORD>(std::size(value)),
                             ini.c_str());
    return value;
}

bool WriteIni(const fs::path& ini, const wchar_t* key, const wchar_t* value) {
    return WritePrivateProfileStringW(L"General", key, value, ini.c_str()) != FALSE;
}

// -------------------------------------------------------------- plugins

bool IsPluginName(const std::wstring& name) {
    const std::wstring lower = Lower(name);
    // Bare file names only, so nothing outside plugins\ can be reached.
    return name.find_first_of(L"\\/:") == std::wstring::npos &&
           (lower.ends_with(L".asi") || lower.ends_with(L".asi.disabled"));
}

Result CheckPlugin(const std::wstring& targetDir, const std::wstring& fileName) {
    if (!IsFolder(targetDir)) {
        return Fail(L"Folder not found: " + targetDir);
    }
    if (!IsPluginName(fileName)) {
        return Fail(L"Not a plugin file name: " + fileName);
    }
    if (!IsFile(fs::path(targetDir) / L"plugins" / fileName)) {
        return Fail(L"Plugin not found: " + fileName);
    }
    return {};
}

} // namespace

RuntimeInfo ResolveRuntimeDirectory(const std::wstring& selectedDir) {
    if (!IsFolder(selectedDir)) {
        return {};
    }
    Candidate best;
    Search(selectedDir, 0, 2, best);
    return ToInfo(best);
}

RuntimeInfo AutoDetectRuntimeDirectory() {
    std::vector<fs::path> roots;
    wchar_t profile[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    if (length != 0 && length < MAX_PATH) {
        roots.push_back(fs::path(profile) / L"Desktop");
        roots.push_back(fs::path(profile) / L"Downloads");
    }
    roots.emplace_back(L"C:\\Games");

    Candidate best;
    for (const fs::path& root : roots) {
        Search(root, 0, 3, best);
    }
    return best.rank == kUnknown ? RuntimeInfo{} : ToInfo(best);
}

ProxyStatus InspectProxyStatus(const std::wstring& targetDir, const std::wstring& proxyName) {
    ProxyStatus status;
    if (!IsFolder(targetDir) || !IsProxyName(proxyName)) {
        return status;
    }
    const fs::path dir = fs::absolute(targetDir);
    const fs::path dll = dir / proxyName;
    status.hasOriginalBackup = IsFile(dir / BackupName(proxyName));
    if (IsFile(dll)) {
        status.version = ViceVersionResource(dll);
        if (status.version.empty() && IsViceV100(dll)) {
            status.version = L"1.0.0";
        }
        status.state = status.version.empty() ? ProxyState::ThirdParty : ProxyState::ViceASI;
    }
    return status;
}

Result InstallViceASI(const InstallOptions& opts) {
    if (!IsProxyName(opts.proxyName)) {
        return Fail(L"Unsupported DLL name: " + opts.proxyName);
    }
    if (!IsFolder(opts.targetDir)) {
        return Fail(L"Folder not found: " + opts.targetDir);
    }
    // Absolute: a relative .ini path would be written to the Windows folder.
    const fs::path dir = fs::absolute(opts.targetDir);
    const fs::path source =
        (opts.sourceDir.empty() ? ExeFolder() / L"dlls" : fs::path(opts.sourceDir)) / opts.proxyName;
    if (!IsFile(source)) {
        return Fail(L"Missing " + source.wstring() + L". Extract the whole ViceASI archive first.");
    }

    const fs::path target = dir / opts.proxyName;
    const fs::path ini = dir / L"ViceASI.ini";
    const std::wstring backupName = BackupName(opts.proxyName);
    const fs::path backup = dir / backupName;
    const ProxyStatus status = InspectProxyStatus(dir.wstring(), opts.proxyName);
    const bool chain = status.state == ProxyState::ThirdParty;
    if (chain) {
        if (!opts.chainThirdParty) {
            return Fail(opts.proxyName + L" belongs to another mod. Enable chain-loading or pick another DLL name.");
        }
        if (status.hasOriginalBackup) {
            return Fail(backupName + L" already exists. Move it away first so it isn't overwritten.");
        }
        const std::wstring current = ReadChain(ini);
        if (!current.empty() && !SameName(current, backupName)) {
            return Fail(L"ViceASI.ini already chain-loads " + current + L". Only one DLL can be chained.");
        }
    }

    std::error_code ec;
    fs::create_directories(dir / L"plugins", ec);
    if (ec) {
        return Fail(L"Couldn't create the plugins folder in " + dir.wstring());
    }
    // Settings go first: if the folder isn't writable, no DLL has been moved yet.
    if (!WriteIni(ini, L"EnableLog", opts.enableLog ? L"1" : L"0")) {
        return FailWin32(L"Couldn't write ViceASI.ini");
    }
    if (chain && !MoveFileW(target.c_str(), backup.c_str())) {
        return FailWin32(L"Couldn't rename the existing " + opts.proxyName);
    }
    if (!CopyFileW(source.c_str(), target.c_str(), FALSE)) {
        const Result failure = FailWin32(L"Couldn't copy " + opts.proxyName);
        if (chain) {
            MoveFileW(backup.c_str(), target.c_str());
        }
        return failure;
    }
    if (chain && !WriteIni(ini, L"ChainLoad", backupName.c_str())) {
        return FailWin32(L"Installed, but couldn't add ChainLoad to ViceASI.ini");
    }
    return {};
}

Result UninstallViceASI(const std::wstring& targetDir, const std::wstring& proxyName) {
    if (!IsProxyName(proxyName)) {
        return Fail(L"Unsupported DLL name: " + proxyName);
    }
    if (!IsFolder(targetDir)) {
        return Fail(L"Folder not found: " + targetDir);
    }
    const fs::path dir = fs::absolute(targetDir);
    const fs::path target = dir / proxyName;
    const std::wstring backupName = BackupName(proxyName);
    const ProxyStatus status = InspectProxyStatus(dir.wstring(), proxyName);
    if (status.state == ProxyState::ThirdParty) {
        return Fail(proxyName + L" isn't ViceASI, so it was left alone.");
    }
    if (status.state == ProxyState::Missing && !status.hasOriginalBackup) {
        return Fail(L"ViceASI isn't installed as " + proxyName + L" here.");
    }
    if (status.state == ProxyState::ViceASI && !DeleteFileW(target.c_str())) {
        return FailWin32(L"Couldn't remove " + proxyName);
    }
    if (status.hasOriginalBackup && !MoveFileW((dir / backupName).c_str(), target.c_str())) {
        return FailWin32(L"Couldn't restore " + backupName);
    }
    const fs::path ini = dir / L"ViceASI.ini";
    if (SameName(ReadChain(ini), backupName) && !WriteIni(ini, L"ChainLoad", nullptr)) {
        return FailWin32(L"Uninstalled, but couldn't remove ChainLoad from ViceASI.ini");
    }
    return {};
}

std::vector<PluginInfo> ListPlugins(const std::wstring& targetDir) {
    std::vector<PluginInfo> plugins;
    if (!IsFolder(targetDir)) {
        return plugins;
    }
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(targetDir) / L"plugins", ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        std::error_code typeError;
        if (it->is_regular_file(typeError) && IsPluginName(name)) {
            plugins.push_back({ name, Lower(name).ends_with(L".asi") });
        }
    }
    std::sort(plugins.begin(), plugins.end(), [](const PluginInfo& a, const PluginInfo& b) {
        return Lower(a.fileName) < Lower(b.fileName);
    });
    return plugins;
}

Result SetPluginEnabled(const std::wstring& targetDir, const std::wstring& fileName, bool enabled) {
    if (Result check = CheckPlugin(targetDir, fileName); !check.ok) {
        return check;
    }
    constexpr std::wstring_view suffix = L".disabled";
    const bool isEnabled = !Lower(fileName).ends_with(suffix);
    if (isEnabled == enabled) {
        return {};
    }
    const std::wstring renamed = enabled ? fileName.substr(0, fileName.size() - suffix.size())
                                         : fileName + std::wstring(suffix);
    const fs::path folder = fs::path(targetDir) / L"plugins";
    if (!MoveFileW((folder / fileName).c_str(), (folder / renamed).c_str())) {
        return FailWin32(L"Couldn't rename " + fileName + L" to " + renamed);
    }
    return {};
}

Result AddPlugins(const std::wstring& targetDir, const std::vector<std::wstring>& sourcePaths) {
    if (!IsFolder(targetDir)) {
        return Fail(L"Folder not found: " + targetDir);
    }
    // Check everything before copying anything.
    for (const std::wstring& source : sourcePaths) {
        if (!Lower(source).ends_with(L".asi") || !IsFile(source)) {
            return Fail(L"Not an .asi plugin: " + source);
        }
    }
    const fs::path folder = fs::path(targetDir) / L"plugins";
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        return Fail(L"Couldn't create " + folder.wstring());
    }
    for (const std::wstring& source : sourcePaths) {
        // Overwrites: adding a newer build of a plugin updates it.
        if (!CopyFileW(source.c_str(), (folder / fs::path(source).filename()).c_str(), FALSE)) {
            return FailWin32(L"Couldn't copy " + source);
        }
    }
    return {};
}

Result RemovePlugin(const std::wstring& targetDir, const std::wstring& fileName) {
    if (Result check = CheckPlugin(targetDir, fileName); !check.ok) {
        return check;
    }
    if (!DeleteFileW((fs::path(targetDir) / L"plugins" / fileName).c_str())) {
        return FailWin32(L"Couldn't remove " + fileName);
    }
    return {};
}

} // namespace viceasi
