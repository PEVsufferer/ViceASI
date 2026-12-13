# Third-Party Notices

ViceASI (part of ViceSuite) is GPL-3.0-or-later. It contains **no third-party source code**: no hooking
library, no UI toolkit and no vendored files.

What a release links against:

| Component | Where it comes from | License |
| --- | --- | --- |
| Microsoft C/C++ runtime (static, `/MT`) | Visual Studio | [Microsoft Visual C++ redistributable terms](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) |
| Windows API, GDI+, Common Controls | Windows (loaded from System32 at runtime) | Part of Windows; not redistributed |

ViceASI does not include or redistribute Ultimate ASI Loader. It is a separate, compatible loader.

`assets/app.ico`, `assets/logo.png` and `assets/banner.png` are ViceSuite artwork owned by the project
author and are covered by this repository's license.
