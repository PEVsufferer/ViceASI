# Changelog

## v1.0.0
- Initial release: `dinput8.dll`, `winmm.dll` and `version.dll` proxy loaders.
- Loads `*.asi` from the game folder, `plugins\` and `scripts\`, calling `InitializeASI` where exported.
- Optional `ViceASI.ini` for logging, plugin folders and chain-loading one extra DLL.
