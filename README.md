# ViceASI

A small, readable x64 ASI loader. Drop one DLL next to a game and it loads your `.asi` plugins at startup.

## Why

- **Auditable.** The whole loader is [`src/loader.cpp`](src/loader.cpp) plus a short assembly forwarder.
- **No injection.** Windows loads it because the game asks for that DLL name. It never calls `OpenProcess` or `CreateRemoteThread`, and it has no network code.

**Single-player, offline only.** Anti-cheat systems can treat any loader as a cheat.

## Install

Download `ViceASI-v<version>-win64.zip` from the Releases page and extract all of it.

**With Setup:** run `ViceASI-Setup.exe`. It looks for the game on your Desktop, in Downloads and in `C:\Games`; otherwise pick the game folder with **Browse...**. Choose a DLL name, click **Install / Update**, then add plugins with **+ Add .asi...** or by dropping them onto the window. Setup needs no admin rights and changes nothing outside the game folder.

**By hand:**

1. Copy **one** DLL from `dlls\` into the folder that holds the game's `.exe`:
   - `winmm.dll` (recommended)
   - `dinput8.dll` or `version.dll`, if the game folder already has a `winmm.dll` or the game never loads it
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

To uninstall, click **Uninstall** in Setup, or delete the DLL.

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
; Write ViceASI.log next to the DLL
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

Read `ViceASI.log`. It lists every folder searched, every plugin loaded, whether `InitializeASI` ran, and the Windows error code for anything that failed.

| In the log | Meaning |
|---|---|
| No log file at all | The game never loaded the DLL. Try one of the other two names. |
| `error 126` | The plugin needs a DLL that Windows can't find. Put it next to the game's `.exe`. |
| `error 193` | Not a 64-bit DLL. |

Antivirus tools sometimes flag proxy DLLs. Compare your download with `SHA256SUMS.txt`, or build it yourself.

## Build from source

Windows, Visual Studio 2022 or newer with the C++ workload, and CMake 3.20+.

```powershell
cmake -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\package_release.ps1
```

The DLLs are written to `build\bin\`, and `ViceASI-Setup.exe` to `build\Release\`. The lists in [`exports/`](exports) define what each one forwards to the real DLL in the Windows system directory.

## License

GNU GPL v3. See [LICENSE](LICENSE).
