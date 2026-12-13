// SPDX-License-Identifier: GPL-3.0-or-later
// Install logic behind ViceASI-Setup. No UI here; every function is safe to call from a GUI.
#pragma once

#include <string>
#include <vector>

namespace viceasi {

struct RuntimeInfo {
    bool found = false;
    std::wstring resolvedDir;
    std::wstring detectedExeName;
};

// Looks in selectedDir and two folder levels below it for the game's real .exe.
// A known game name wins; otherwise the largest .exe that isn't a launcher or installer.
RuntimeInfo ResolveRuntimeDirectory(const std::wstring& selectedDir);

// Searches Desktop, Downloads and C:\Games three levels deep. Known game names only:
// "largest .exe in Downloads" would be a guess. Can take a moment; keep it off the UI thread.
RuntimeInfo AutoDetectRuntimeDirectory();

enum class ProxyState { Missing, ViceASI, ThirdParty };

struct ProxyStatus {
    ProxyState state = ProxyState::Missing;
    bool hasOriginalBackup = false;  // <stem>_orig.dll exists
    std::wstring version;            // ViceASI only, e.g. "1.1.0.0"
};

// Never executes code from the inspected DLL.
ProxyStatus InspectProxyStatus(const std::wstring& targetDir, const std::wstring& proxyName);

struct Result {
    bool ok = true;
    std::wstring error;  // readable message when !ok
};

struct InstallOptions {
    std::wstring targetDir;
    std::wstring proxyName = L"dinput8.dll";  // dinput8.dll, winmm.dll or version.dll
    bool chainThirdParty = false;             // keep a third-party DLL as <stem>_orig.dll and load it
    bool enableLog = true;
    std::wstring sourceDir;                   // empty: the dlls\ folder next to this .exe
};

// Refuses to overwrite a third-party DLL unless chainThirdParty is set.
Result InstallViceASI(const InstallOptions& opts);

// Removes the ViceASI proxy and puts <stem>_orig.dll back. Plugins and the .ini stay.
Result UninstallViceASI(const std::wstring& targetDir, const std::wstring& proxyName);

struct PluginInfo {
    std::wstring fileName;  // as on disk: "x.asi" or "x.asi.disabled"
    bool enabled = false;
};

// These act on <targetDir>\plugins\. fileName is a bare name as returned by ListPlugins.
std::vector<PluginInfo> ListPlugins(const std::wstring& targetDir);
Result SetPluginEnabled(const std::wstring& targetDir, const std::wstring& fileName, bool enabled);
Result AddPlugins(const std::wstring& targetDir, const std::vector<std::wstring>& sourcePaths);
Result RemovePlugin(const std::wstring& targetDir, const std::wstring& fileName);

} // namespace viceasi
