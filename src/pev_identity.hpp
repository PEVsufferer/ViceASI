// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Who made this binary and where its source is, kept in a read-only PE section of its own
// (.pevinfo) so any PE viewer can read it. VICEASI_VERSION comes from CMake.

#define PEV_BANNER "ViceASI by PEVsufferer - https://github.com/PEVsufferer/ViceASI"
#define PEV_BANNER_W L"ViceASI by PEVsufferer - https://github.com/PEVsufferer/ViceASI"

namespace pev {

#pragma section(".pevinfo", read)
__declspec(allocate(".pevinfo")) inline const char kIdentity[] =
    "Project: ViceASI\n"
    "Version: " VICEASI_VERSION "\n"
    "Author: PEVsufferer\n"
    "Repository: https://github.com/PEVsufferer/ViceASI\n"
    "License: GPL-3.0\n";

// Called at startup: a volatile read the optimizer must keep, so /O2 and /OPT:REF keep kIdentity.
inline char AnchorIdentity() noexcept {
    return *static_cast<const volatile char*>(kIdentity);
}

}  // namespace pev
