# Third-party code and data in Clearpane

Clearpane (`Clearpane.nro`) is built from NXThemes Installer's source with Clearpane's changes (`CLEARPANE.md`).
This lists what else goes into it. Each component's own notice, in its folder in this repository or in its package,
is the one that applies.

| Component | Where | Licence |
| --- | --- | --- |
| NXThemes Installer, its update-detection module (ThemeSysmodule) and SwitchThemesCommon, by exelix | the whole repository | GPL-2.0 (`LICENSE`) |
| Key loading based on Lockpick, by shchmue | `SwitchThemesNX/source/SwitchTools/key_loader.cpp` | GPL-2.0 |
| hactool, by SciresM | `SwitchThemesNX/Libs/hactool/` | ISC (`Libs/hactool/source/LICENSE`) |
| Mbed TLS | `SwitchThemesNX/Libs/mbedtls/` | Apache-2.0 (`Libs/mbedtls/LICENSE`) |
| Dear ImGui, by Omar Cornut | `SwitchThemesNX/source/UI/imgui/` | MIT |
| JSON for Modern C++ 3.9.1, by Niels Lohmann | `SwitchThemesNX/source/SwitchThemesCommon/json.hpp` | MIT |
| SOIL2, by Martín Lucas Golini (from SOIL by Jonathan Dummer) | `SwitchThemesNX/Libs/SOIL2/` | public domain / MIT-0 |
| stb_image, stb_image_write, stb_dxt, stb_image_resize2, by Sean Barrett and contributors | `SwitchThemesNX/Libs/stb_image/`, `Libs/SOIL2/` | public domain or MIT |
| zip, by Kuba Podgórski, with miniz | `SwitchThemesNX/Libs/zip/` | the notice in `zip.h` (MIT-style); miniz: MIT |
| libnx, by the Switchbrew contributors | devkitPro package | ISC |
| curl, zlib, GLFW, Mesa, libdrm_nouveau | devkitPro portlibs packages | curl licence, zlib licence, zlib licence, MIT, MIT |
| Inter, by The Inter Project Authors | `SwitchThemesNX/romfs/clearpane/font/` | SIL Open Font License 1.1 (`font/OFL.txt`) |
| Open Sans (the app's own interface font, from upstream) | `SwitchThemesNX/romfs/opensans.ttf` | as upstream ships it |
| The theme's data (patch sets, parts) | `SwitchThemesNX/romfs/clearpane/` | GPL-2.0-or-later; the art in it CC BY 4.0 (`romfs/clearpane/LICENSE.md`) |

NXThemes Installer's lock-screen HOME Menu patches aren't bundled for firmware 21.0.0: like NXThemes Installer,
Clearpane downloads them from [exelix11/theme-patches](https://github.com/exelix11/theme-patches) when it starts.
The older ones in `SwitchThemesNX/romfs/patches/` are upstream's.
