// SPDX-License-Identifier: GPL-3.0-or-later
// Dummy .asi: records each call next to the host executable as "<file name> <what>".
#include <Windows.h>

#include <filesystem>
#include <fstream>

namespace {

HMODULE g_self = nullptr;

#ifndef NO_INITIALIZE_ASI
std::filesystem::path PathOf(HMODULE module) {
    wchar_t buffer[MAX_PATH]{};
    GetModuleFileNameW(module, buffer, MAX_PATH);
    return buffer;
}

void Record(const char* what) {
    std::ofstream out(PathOf(nullptr).parent_path() / L"events.txt", std::ios::app);
    out << PathOf(g_self).filename().string() << ' ' << what << '\n';
}
#endif

} // namespace

#ifndef NO_INITIALIZE_ASI
extern "C" __declspec(dllexport) void InitializeASI() { Record("init"); }
// Must never be called by ViceASI.
extern "C" __declspec(dllexport) int vise_plugin_init(const void*, void*) {
    Record("vise");
    return 0;
}
#endif

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
    }
    return TRUE;
}
