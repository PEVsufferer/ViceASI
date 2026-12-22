<p align="center"><img src="assets/banner.png" alt="ViceASI — part of ViceSuite" width="100%"></p>

> Part of **[ViceSuite](https://github.com/PEVsufferer/ViceSuite)**: **ViceASI** · [ViceCrash](https://github.com/PEVsufferer/ViceCrash) · [ViceMon](https://github.com/PEVsufferer/ViceMon) · [ViceCam](https://github.com/PEVsufferer/ViceCam) · [VImenu](https://github.com/PEVsufferer/VImenu) · [ViceDrive](https://github.com/PEVsufferer/ViceDrive). `ViceASI.log` lives in `%LOCALAPPDATA%\ViceSuite\ViceASI\`; `ViceASI.ini` stays beside the proxy DLL, where Setup writes it.

# ViceASI

A small, readable x64 ASI loader with a native Setup & Plugin Manager. One DLL next to a game loads your `.asi` plugins at startup, and `ViceASI-Setup.exe` installs it for you.

## Why

- **Auditable.** The whole loader is [`src/loader.cpp`](src/loader.cpp) plus a short assembly forwarder.
- **No injection.** Windows loads it because the game asks for that DLL name. It never calls `OpenProcess` or `CreateRemoteThread`, and it has no network code.

**Single-player, offline only.** Anti-cheat systems can treat any loader as a cheat.

## Install

Download `ViceASI-v<version>-win64.zip` from the [Releases page](https://github.com/PEVsufferer/ViceASI/releases/latest) and extract all of it:

```
ViceASI-Setup.exe      ← Setup & Plugin Manager
dlls\
├── winmm.dll
├── dinput8.dll
└── version.dll
SHA256SUMS.txt
README.md
LICENSE
THIRD_PARTY_NOTICES.md
```

Keep `dlls\` next to `ViceASI-Setup.exe`; Setup copies the DLL from there.

### With Setup (recommended)

1. Run `ViceASI-Setup.exe`.
2. It searches your Desktop, Downloads and `C:\Games` for the game. If it doesn't find it, pick the game folder with **Browse...**.
3. Keep `winmm.dll` selected, or choose another DLL name, and click **Install / Update**.
4. Add plugins with **+ Add .asi...** or by dragging them onto the window. The switch on each row enables or disables a plugin.

If the game folder already has a DLL with that name from another mod, Setup keeps it as `<name>_orig.dll` and chain-loads it. **Uninstall** removes ViceASI, puts that DLL back and leaves your plugins alone.

Setup is a plain Win32 program: no admin rights, no network access, and it only changes files in the game folder.

### By hand

1. Copy **one** DLL from `dlls\` into the folder that holds the game's `.exe`:
   - `winmm.dll` (recommended)
   - `dinput8.dll` or `version.dll`, if the game folder already has a `winmm.dll` or the game never loads it

   Don't overwrite a DLL that's already there. Either pick another name, or rename the existing one to `<name>_orig.dll` (e.g. `winmm_orig.dll`) and put this in `ViceASI.ini`:

   ```ini
   [General]
   ChainLoad=winmm_orig.dll
   ```
2. Put your plugins (`VImenu.asi`, `ViceCam.asi`, `ViceMon.asi` or any other `.asi`) in `plugins\`, `scripts\` or next to the DLL.
3. Start the game.

```
Game\
├── game.exe
├── winmm.dll          ← ViceASI
└── plugins\
    ├── VImenu.asi
    ├── ViceCam.asi
    └── ViceMon.asi
```

To uninstall by hand, delete the DLL. If you renamed another mod's DLL to `<name>_orig.dll`, rename it back and remove the `ChainLoad` line.

Use ViceASI **or** VISE to load a given plugin, not both. ViceASI never calls `vise_plugin_init`, so `VImenu` and `ViceCam` run in `Standalone ASI` mode under it.

## How plugins load

- Folders are searched in order: the DLL's folder, `plugins\`, `scripts\`. Files load alphabetically within each.
- A file name is loaded once. If `ViceCam.asi` is in two folders, the first one wins.
- If a plugin exports `InitializeASI`, it is called once, right after loading.
- Loading happens on a separate thread, outside the Windows loader lock.
- If two ViceASI DLLs are installed, only one loads plugins.

## Configuration (optional)

No configuration is needed. To change defaults, create `ViceASI.ini` next to the DLL:

```ini
[General]
; Write ViceASI.log to %LOCALAPPDATA%\ViceSuite\ViceASI\
EnableLog=1
; Comma-separated folders, relative to the DLL, searched in this order
PluginFolders=.,plugins,scripts
; Same as [Chain] ProxyDLL below; ViceASI-Setup writes this one
ChainLoad=

[Chain]
; Another DLL to load before the plugins, e.g. ReShade under a different name
ProxyDLL=
```

`ProxyDLL` only loads that DLL. Calls to `dinput8` / `winmm` / `version` still go to the Windows originals, so it suits DLLs that install their own hooks.

## Troubleshooting

Read `%LOCALAPPDATA%\ViceSuite\ViceASI\ViceASI.log` (Setup's **View ViceASI.log** opens it). It lists every folder searched, every plugin loaded, whether `InitializeASI` ran, and the Windows error code for anything that failed.

| In the log | Meaning |
|---|---|
| No log file at all | The game never loaded the DLL. Try one of the other two names. |
| `error 126` | The plugin needs a DLL that Windows can't find. Put it next to the game's `.exe`. |
| `error 193` | Not a 64-bit DLL. |

## Security & Verification

- **Offline, single-player only:** ViceASI and `ViceASI-Setup.exe` contain no networking code, no telemetry, and no injection (`OpenProcess` / `CreateRemoteThread`). Do not use it online or alongside anti-cheat software.
- **License:** Licensed under **GPL-3.0-or-later** (see [LICENSE](LICENSE)); build/runtime component notes are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **Verify downloads:** Antivirus tools sometimes flag proxy DLLs. Every release includes `SHA256SUMS.txt` (plus a per-file `SHA256SUMS.txt` inside the archive) and GitHub build-provenance attestations:

```powershell
Get-FileHash .\ViceASI-v<version>-win64.zip -Algorithm SHA256
gh attestation verify .\ViceASI-v<version>-win64.zip --owner PEVsufferer
```

You can also audit the source and build it yourself below.

## Build from source

Windows, Visual Studio 2022 or newer with the C++ workload, and CMake 3.20+.

```powershell
cmake -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\package_release.ps1
```

The DLLs are written to `build\bin\`, and `ViceASI-Setup.exe` to `build\Release\`. The lists in [`exports/`](exports) define what each one forwards to the real DLL in the Windows system directory.

## More DirectX 12 & .asi Tools by PEVsufferer

| Tool | What it does |
| --- | --- |
| **[ViceASI](https://github.com/PEVsufferer/ViceASI)** (this repo) | Small, auditable x64 `.asi` loader with a Setup & Plugin Manager. |
| [ViceCam](https://github.com/PEVsufferer/ViceCam) | DirectX 12 freecam, teleport and benchmark-tour overlay for controller and keyboard/mouse. |
| [ViceCrash](https://github.com/PEVsufferer/ViceCrash) | Crash catcher, D3D12 DRED GPU-fault analyzer and diagnostic viewer. |
| [ViceMon](https://github.com/PEVsufferer/ViceMon) | In-process DirectX 12 performance overlay and FrameView-compatible CSV benchmarker. |
| [VImenu](https://github.com/PEVsufferer/VImenu) | Single-player, offline mod menu and trainer overlay for DirectX 12. |
| [ViceDrive](https://github.com/PEVsufferer/ViceDrive) | Digital vehicle dash and custom car radio overlay for DirectX 12. |
| [ViceSuite](https://github.com/PEVsufferer/ViceSuite) | Hub for all six: unified keymap, `%LOCALAPPDATA%\ViceSuite\` layout and the all-in-one bundle. |

## License

GNU GPL v3. See [LICENSE](LICENSE).

Free & open source forever — if you'd like to help cover dev costs or buy me a coffee, [Ko-fi](https://ko-fi.com/devsott) is open (totally optional!).
