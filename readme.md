# Clearpane

A glassy theme for the Nintendo Switch HOME Menu and its system screens, in dark and light, installed and removed
with one button. Clearpane is a fork of [NXThemes Installer](https://github.com/exelix11/SwitchThemeInjector) by
exelix; the original README is in that repository and in this one's history.

| Dark | Light |
| --- | --- |
| ![HOME Menu in dark](docs/images/home-dark.png) | ![HOME Menu in light](docs/images/home-light.png) |
| ![System Settings > Themes in dark](docs/images/settings-dark.png) | ![System Settings > Themes in light](docs/images/settings-light.png) |
| ![Quick Settings in dark](docs/images/quick-settings-dark.png) | ![Quick Settings in light](docs/images/quick-settings-light.png) |

The HOME Menu, System Settings > Themes and Quick Settings (hold HOME), drawn with made-up games. The console looks the
same apart from small details, such as the clock's digits and the battery.

## What it themes

- **The full theme** (firmware 21.0.0): the HOME Menu and its dialogs, the lock screen, All Software, System Settings,
  News, the User page and its profile settings, Player Select, the game options menu, Controllers, the Album,
  the software keyboard, Quick Settings, the POWER menu, pop-up notifications, the HOME Menu's other screens, eight
  other system apps, the system font (Inter) and the colour of screen changes.
- **Parts only** (firmware 20.0.0 and later without a full set): the HOME Menu and its dialogs, the lock screen,
  All Software, Settings, News, the User page, Player Select and the system font. The other screens stay stock, and
  screen changes may flash grey. Nintendo draws Quick Settings, the POWER menu and pop-ups dark under Basic Light too,
  so with parts only they're dark beside the light style. Parts only is best effort: it's built on your console for a
  firmware nobody has checked it on.

Clearpane needs a Switch running [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere).

## Dark and light

Clearpane installs both styles and follows **System Settings > Themes**: Basic Dark gives the dark style, Basic Light
the light one. After changing the setting, restart the console: the style changes while it starts. Until then the
screens keep the old style and only the colour of screen changes follows. With the full theme, that page says so in red
(in English, whatever the console's language).

## Install

1. Copy `Clearpane.nro` to the SD card's `/switch/` folder.
2. Open Clearpane from the homebrew menu.
3. Press **Install** (or **Install parts only**), then restart the console.

Clearpane reads the system's own files on your console, checks each one against the hash it expects, and builds the
theme from them in memory. It writes nothing until every file is built and checked. It ships no Nintendo files.

The lock screen needs NXThemes Installer's small HOME Menu patch for your firmware. Clearpane, like NXThemes Installer,
downloads it from [exelix's theme-patches](https://github.com/exelix11/theme-patches) when it starts. If that fails
(the Switch is offline, or its connection isn't up yet right after a restart), Clearpane's page says so, and Install
leaves the lock screen stock: open Clearpane again once the Switch is online (or use the "Themes patches" page), then
press **Install again**.

## Uninstall

Open Clearpane, press **Remove**, then restart. Remove deletes exactly the files Clearpane wrote. If another theme or
tool has replaced some of them since, it lists them and asks whether to delete them too. Other mods are left alone.

## Firmware updates

Clearpane installs a small boot guard. At every start it puts the right style in place, and it compares the firmware the
theme was made for with the one that runs:

- **After an update** it moves the theme's files aside, so the console starts with the stock look instead of
  crashing. Open Clearpane: it offers to install for the new firmware (the full theme if this version has a set for
  it, otherwise the parts), or to remove everything.
- **Back on the old firmware** (or on the other MMC, below) it moves that firmware's files back.

The guard takes the place of NXThemes Installer's update-detection module, which only protects the HOME Menu. Remove
puts that module back if it was there before.

## emuMMC and sysMMC on different firmware

Both start from the same SD card. Install once on each; the guard swaps the right files in at every start. A sysMMC
that runs without Atmosphère loads nothing from the SD card, so it needs nothing.

## If the console doesn't start

If it still reaches the HOME Menu, open Clearpane and press **Remove**. If it doesn't, put the SD card in a PC and
delete these folders, as far as they exist:

| Folder | What it is |
| --- | --- |
| `atmosphere/contents/0100000000001000/` | the HOME Menu's theme files (try this first) |
| `atmosphere/contents/00FF007468656D65/` | Clearpane's boot guard |
| `atmosphere/contents/0100000000000811/`, `0100000000000039/` | the system font |
| `atmosphere/contents/010000000000100C/` | Quick Settings, the POWER menu and pop-ups |
| `atmosphere/contents/0100000000001008/` | the keyboard |
| `atmosphere/contents/<title>/romfs/lyt/` | any other screen that fails to open |
| `atmosphere/exefs_patches/clearpane_fade/` | the screen-change colour |
| `config/clearpane/` | Clearpane's record, the guard's lists and the files it keeps aside (the other style's too) |

## Help test it

Clearpane is tested on a Switch Lite on firmware 21.0.0, in both styles. TV mode, attached Joy-Con, other models and
other firmware haven't been seen yet. If you try them, please open an issue with the "Console test" template.

## How it's built

- The app builds in GitHub Actions (`.github/workflows/clearpane.yml`) in the devkitPro container, after the boot
  guard's scenario tests and the app's own tests pass on Linux.
- The patch set for each firmware (`SwitchThemesNX/romfs/clearpane/`) holds deltas for both styles: instructions that
  copy from the console's original file plus the theme's own bytes, with the SHA-256 of the original and of the result.
  A check on the PC makes sure no stretch of Nintendo's bytes is carried.
- The theme's sources (layouts, art, the build scripts) are in
  [ComradeYano/clearpane-theme](https://github.com/ComradeYano/clearpane-theme).
- `CLEARPANE.md` lists every change made to NXThemes Installer.

## Credits and licences

- Clearpane by ComradeYano, based on NXThemes Installer and its update-detection module by
  [exelix](https://github.com/exelix11) (GPL-2.0, `LICENSE`). The fork stays under the GPL-2.0.
- The theme's data in `SwitchThemesNX/romfs/clearpane/`: GPL-2.0-or-later, and CC BY 4.0 for the art in it
  (wallpaper, backgrounds, icons); see `SwitchThemesNX/romfs/clearpane/LICENSE.md`.
- [Inter](https://github.com/rsms/inter) by The Inter Project Authors, under the SIL Open Font License 1.1
  (`SwitchThemesNX/romfs/clearpane/font/OFL.txt`).
- Libraries built into the app: `THIRD-PARTY.md`.
- Thanks to the Themezer layout documentation and Atmosphère's LayeredFS and exefs patches, which make themes
  possible at all.

Clearpane is not affiliated with or endorsed by Nintendo. "Nintendo Switch" is used only to say what it runs on.
