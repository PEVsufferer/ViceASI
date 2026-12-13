// SPDX-License-Identifier: GPL-3.0-or-later
// Usage: setup_core_tests <built ViceASI proxy dll>
#include "setup_core.hpp"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace viceasi;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::cout << "FAILED: " << what << std::endl;
        ++g_failures;
    }
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

std::wstring Ini(const fs::path& dir, const wchar_t* key) {
    wchar_t value[260]{};
    GetPrivateProfileStringW(L"General", key, L"", value, 260, (dir / L"ViceASI.ini").c_str());
    return value;
}

void TestResolve(const fs::path& root) {
    const fs::path game = root / L"resolve";
    Write(game / L"AmericasLauncher.exe", std::string(5000, 'x'));
    Write(game / L"unins000.exe", std::string(5000, 'x'));
    Write(game / L"setup.exe", std::string(5000, 'x'));
    Write(game / L"ViceASI-Setup.exe", std::string(5000, 'x'));
    Check(!ResolveRuntimeDirectory(game.wstring()).found, "launchers and installers are never the runtime");

    Write(game / L"bin/small.exe", "x");
    Write(game / L"bin/big.exe", std::string(100, 'x'));
    RuntimeInfo info = ResolveRuntimeDirectory(game.wstring());
    Check(info.found && info.detectedExeName == L"big.exe", "falls back to the largest exe");

    Write(game / L"a/b/Victory_Shipping.exe", "x");
    info = ResolveRuntimeDirectory(game.wstring());
    Check(info.found && info.detectedExeName == L"Victory_Shipping.exe", "known name beats size, any case");
    Check(fs::path(info.resolvedDir) == game / L"a/b", "resolved to the exe's folder");

    Write(game / L"a/game_scarlett_master.exe", "x");
    Check(ResolveRuntimeDirectory(game.wstring()).detectedExeName == L"game_scarlett_master.exe",
          "earlier known name wins");

    Write(root / L"deep/1/2/3/victory.exe", "x");
    Check(!ResolveRuntimeDirectory((root / L"deep").wstring()).found, "stops after two subfolder levels");
    Check(!ResolveRuntimeDirectory((root / L"nope").wstring()).found, "missing folder");
    Check(!ResolveRuntimeDirectory(L"").found, "empty path");
}

void TestAutoDetect(const fs::path& root) {
    const fs::path profile = root / L"profile";
    Write(profile / L"Downloads/random-installer.exe", std::string(100, 'x'));
    Write(profile / L"Desktop/1/2/3/game_scarlett_master.exe", "x");
    SetEnvironmentVariableW(L"USERPROFILE", profile.c_str());
    const RuntimeInfo info = AutoDetectRuntimeDirectory();
    Check(info.found && info.detectedExeName == L"game_scarlett_master.exe", "auto-detect finds it 3 deep");
}

void TestInstall(const fs::path& root, const fs::path& proxy) {
    const fs::path source = root / L"dlls";
    fs::create_directories(source);
    for (const wchar_t* name : { L"dinput8.dll", L"winmm.dll" }) {
        fs::copy_file(proxy, source / name);
    }
    const fs::path game = root / L"game";
    fs::create_directories(game);
    const std::wstring dir = game.wstring();

    Check(InspectProxyStatus(dir, L"dinput8.dll").state == ProxyState::Missing, "status: missing");
    Write(game / L"dinput8.dll", "some other mod");
    Check(InspectProxyStatus(dir, L"dinput8.dll").state == ProxyState::ThirdParty, "status: junk is third-party");
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    fs::copy_file(fs::path(system) / L"version.dll", game / L"version.dll");
    Check(InspectProxyStatus(dir, L"version.dll").state == ProxyState::ThirdParty,
          "status: a DLL with someone else's version resource is third-party");
    fs::copy_file(proxy, game / L"winmm.dll");
    Check(InspectProxyStatus(dir, L"winmm.dll").state == ProxyState::ViceASI, "status: built proxy is ViceASI");
    Check(InspectProxyStatus(dir, L"winmm.dll").version == VICEASI_FILE_VERSION,
          "status: version read from the DLL (proxy.rc matches the CMake version)");
    Check(InspectProxyStatus(dir, L"version.dll").version.empty(), "status: no version for third-party");
    const wchar_t legacy[] = L"MZ Local\\ViceASI-";
    Write(game / L"winmm.dll", std::string(reinterpret_cast<const char*>(legacy), sizeof(legacy)));
    Check(InspectProxyStatus(dir, L"winmm.dll").state == ProxyState::ViceASI, "status: v1.0.0 is ViceASI");
    Check(InspectProxyStatus(dir, L"winmm.dll").version == L"1.0.0", "status: v1.0.0 version");
    fs::remove(game / L"winmm.dll");

    InstallOptions opts;
    opts.targetDir = dir;
    opts.sourceDir = source.wstring();
    Check(!InstallViceASI(opts).ok, "won't overwrite third-party without chaining");
    Check(Read(game / L"dinput8.dll") == "some other mod", "third-party untouched after refusal");

    opts.chainThirdParty = true;
    opts.enableLog = false;
    Check(InstallViceASI(opts).ok, "install with chain");
    Check(InspectProxyStatus(dir, L"dinput8.dll").state == ProxyState::ViceASI, "proxy installed");
    Check(InspectProxyStatus(dir, L"dinput8.dll").hasOriginalBackup, "backup reported");
    Check(Read(game / L"dinput8_orig.dll") == "some other mod", "third-party kept as _orig");
    Check(fs::is_directory(game / L"plugins"), "plugins folder created");
    Check(Ini(game, L"ChainLoad") == L"dinput8_orig.dll", "ChainLoad written");
    Check(Ini(game, L"EnableLog") == L"0", "EnableLog written");

    opts.enableLog = true;
    Check(InstallViceASI(opts).ok, "reinstall over ourselves");
    Check(Read(game / L"dinput8_orig.dll") == "some other mod", "reinstall keeps the backup");
    Check(Ini(game, L"ChainLoad") == L"dinput8_orig.dll", "reinstall keeps ChainLoad");
    Check(Ini(game, L"EnableLog") == L"1", "EnableLog updated");

    InstallOptions second = opts;
    second.proxyName = L"winmm.dll";
    Write(game / L"winmm.dll", "another mod");
    Check(!InstallViceASI(second).ok, "only one DLL can be chained");
    Check(Read(game / L"winmm.dll") == "another mod", "second third-party untouched");

    Write(game / L"plugins/keep.asi", "plugin");
    Check(!UninstallViceASI(dir, L"winmm.dll").ok, "won't delete a third-party DLL");
    Check(Read(game / L"winmm.dll") == "another mod", "third-party survives uninstall");
    Check(UninstallViceASI(dir, L"dinput8.dll").ok, "uninstall");
    Check(Read(game / L"dinput8.dll") == "some other mod", "original restored");
    Check(!fs::exists(game / L"dinput8_orig.dll"), "backup consumed");
    Check(Ini(game, L"ChainLoad").empty(), "ChainLoad cleared");
    Check(fs::exists(game / L"plugins/keep.asi"), "plugins untouched");

    // A leftover backup must never be overwritten.
    Write(game / L"dinput8_orig.dll", "older backup");
    Check(!InstallViceASI(opts).ok, "won't clobber an existing backup");
    Check(Read(game / L"dinput8_orig.dll") == "older backup", "old backup intact");

    opts.proxyName = L"..\\evil.dll";
    Check(!InstallViceASI(opts).ok, "rejects unknown proxy name");
    opts.proxyName = L"dinput8.dll";
    opts.targetDir = (root / L"nope").wstring();
    Check(!InstallViceASI(opts).ok, "rejects missing folder");
    opts.targetDir = L"";
    Check(!InstallViceASI(opts).ok, "rejects empty folder");
}

void TestPlugins(const fs::path& root) {
    const fs::path game = root / L"plug";
    fs::create_directories(game);
    const std::wstring dir = game.wstring();
    Check(ListPlugins(dir).empty(), "no plugins folder");

    Write(root / L"src/b.asi", "b");
    Write(root / L"src/A.ASI", "a");
    Write(root / L"src/readme.txt", "no");
    Check(AddPlugins(dir, { (root / L"src/b.asi").wstring(), (root / L"src/A.ASI").wstring() }).ok, "add");
    Check(!AddPlugins(dir, { (root / L"src/readme.txt").wstring() }).ok, "add rejects non-asi");

    auto list = ListPlugins(dir);
    Check(list.size() == 2 && list[0].fileName == L"A.ASI" && list[1].fileName == L"b.asi", "listed, sorted");

    Check(SetPluginEnabled(dir, L"b.asi", false).ok, "disable");
    list = ListPlugins(dir);
    Check(list.size() == 2 && list[1].fileName == L"b.asi.disabled" && !list[1].enabled, "shown disabled");
    Check(SetPluginEnabled(dir, L"b.asi.disabled", false).ok, "disable twice is fine");
    Check(SetPluginEnabled(dir, L"b.asi.disabled", true).ok, "enable");
    Check(fs::exists(game / L"plugins/b.asi"), "enabled on disk");

    Write(game / L"plugins/b.asi.disabled", "older");
    Check(!SetPluginEnabled(dir, L"b.asi", false).ok, "disable never overwrites");
    Check(Read(game / L"plugins/b.asi.disabled") == "older", "older copy intact");

    Write(game / L"outside.asi", "x");
    Check(!RemovePlugin(dir, L"..\\outside.asi").ok, "no path traversal");
    Check(fs::exists(game / L"outside.asi"), "outside file intact");
    Check(RemovePlugin(dir, L"b.asi").ok && !fs::exists(game / L"plugins/b.asi"), "remove");
    Check(!RemovePlugin(dir, L"b.asi").ok, "removing a missing plugin reports it");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        return 1;
    }
    const fs::path root = fs::temp_directory_path() / (L"viceasi_setup_" + std::to_wstring(GetCurrentProcessId()));
    fs::remove_all(root);
    TestResolve(root);
    TestAutoDetect(root);
    TestInstall(root, argv[1]);
    TestPlugins(root);
    if (g_failures == 0) {
        std::error_code ec;
        fs::remove_all(root, ec);
        std::cout << "ok" << std::endl;
    }
    return g_failures == 0 ? 0 : 1;
}
