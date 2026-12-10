# Changelog

## v1.1.0
- New `ViceASI-Setup.exe`, a native dark-mode Setup & Plugin Manager: finds the game folder, installs and uninstalls the loader (keeping another mod's DLL as `<name>_orig.dll` and chain-loading it), and adds, enables, disables and removes plugins. No admin rights, no network.
- `winmm.dll` is now the recommended DLL name.
- `[General] ChainLoad` in `ViceASI.ini`.
- The log says where to put plugins when none are found.
- The proxy DLLs now carry version information.
- The release archive keeps the DLLs in `dlls\` and includes a `SHA256SUMS.txt` for its files.

## v1.0.0
- Initial release: `dinput8.dll`, `winmm.dll` and `version.dll` proxy loaders.
- Loads `*.asi` from the game folder, `plugins\` and `scripts\`, calling `InitializeASI` where exported.
- Optional `ViceASI.ini` for logging, plugin folders and chain-loading one extra DLL.
