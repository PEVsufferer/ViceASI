# Changelog

## v1.2.1 (2026-12-22)
- CI release workflow now attests `dist/SHA256SUMS.txt` alongside the release `.zip`, proxy DLLs, and `ViceASI-Setup.exe` via `actions/attest-build-provenance@v2`.
- `package_release.ps1` now bundles `THIRD_PARTY_NOTICES.md` inside the release `.zip`.
- Standardized the **Security & Verification** section in `README.md` with offline single-player details, GPL-3.0-or-later licensing, and `SHA256SUMS.txt` + GitHub attestation verification commands.
- Maintenance release only: zero functional or config-breaking changes.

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
