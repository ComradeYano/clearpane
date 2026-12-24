# Clearpane

Clearpane is a fork of [NXThemes Installer](https://github.com/exelix11/SwitchThemeInjector) by exelix, under the
same licence (GPL-2.0, see `LICENSE`). It installs the Clearpane theme for the Nintendo Switch HOME Menu and system
apps with one button (`readme.md`). Not affiliated with or endorsed by Nintendo or by exelix.

- Upstream: github.com/exelix11/SwitchThemeInjector, from commit 66ccc56 (NXThemes Installer 3.0.2). Its history is
  kept; this fork's work is on the `main` branch.
- Every file we change carries a "Modified for Clearpane" note with the date; files we add say "Added for
  Clearpane". The list is below.
- Builds: `.github/workflows/clearpane.yml` (GitHub Actions in the devkitPro container), output `Clearpane.nro`.
  Upstream's own workflows only run on its `master` branch.

## Changes

- 2026-11-11, stage 1: app name and icon (`SwitchThemesNX/Clearpane.jpg`), version 0.1.0, credits naming the
  NXThemes Installer release it's based on, a user agent that still starts with that release
  (`NXThemes/3.0.2 (Clearpane/0.1.0)`), this file and the build workflow. Otherwise the app behaves exactly like
  NXThemes Installer 3.0.2.
- 2026-11-11, stage 2: a "Check system files" page (`source/Pages/ClearpaneCheckPage.*`, listed in `main.cpp`). It
  reads the original files the firmware's patch set needs from the console's system storage and each program's build
  ID, and compares them with the sizes and SHA-256 hashes in `romfs/clearpane/<firmware>.json`. Read-only. Also in
  `SwitchTools/key_loader.cpp`: each program lookup now closes its location resolver and lr session (they were left
  open), and the error names the right call.
- 2026-11-11, stage 3: Install and Remove (`source/SwitchTools/ClearpaneInstall.*`, main page
  `source/Pages/ClearpanePage.*`, first in the list). The patch set (`romfs/clearpane/<firmware>.json`, one delta per
  archive in `romfs/clearpane/<firmware>/`, fade patches, font) carries only our changes: each delta copies from
  Nintendo's original read on the console and adds our bytes. Install checks every program's build ID and every
  original's hash, builds and checks every file in memory, then writes them (temporary name, then rename) and a
  record (`/config/clearpane/installed.json`); Remove deletes exactly the recorded files. Version 0.3.0.
- 2026-11-11, stage 4: the boot guard. `ThemeSysmodule` (NXThemes Installer's update-detection module) now also
  guards every app Clearpane themes: Install writes a list of the files that can crash an app on another firmware
  (`/config/clearpane/guard.txt`, stamped with the firmware's version hash), and at every boot the module moves them
  to `/config/clearpane/sets/<hash>/` when the firmware differs and back when it matches again. The file logic is in
  `ThemeSysmodule/source/guard.c` (plain C, no heap; the stock HOME Menu check moved there unchanged), on a small
  file-system layer (`guard_fs_nx.c`; `test/host/guard_fs_posix.c` for Linux). It runs as soon as the module starts;
  the HOME Menu is still held with the stock hook until it's done; no fatal errors except a held HOME Menu that can't
  be started; a boot log with timings (`/config/clearpane/guard.log`); a test switch
  (`/config/clearpane/guard-test-mismatch`). It keeps the stock `THEME_SYMODULE:3=` tag and adds
  `CLEARPANE_GUARD:1=`. `toolbox.json` names it "Clearpane boot guard" with its real title ID. Scenario tests
  (`test/common/guard_tests.c`) run on Linux in CI before every build (`test/host/`), and on the console in a test app
  (`Makefile.test`, `ClearpaneGuardTest.nro`). Install also writes the module (keeping a module that isn't ours for
  Remove to put back) and the list; Remove deletes them, the stored sets, and only the recorded files that are still
  Clearpane's unless the user says otherwise; the Clearpane page shows the guard's state; the Settings page's module
  section is a status line; "Uninstall everything" also removes Clearpane. Version 0.4.0.
- 2026-11-12, stage 5: parts only on firmware 20.0.0 and later without a patch set
  (`source/SwitchTools/ClearpaneParts.*`): the seven theme parts are built on the console from its own archives with
  the theme engine (NxEntry::DoInstall's steps without its dialogs), then `ClearpaneAnim.*` applies the theme's
  animation edits in place (hold a track, per-key values, rename a pane, replace the group: the operations of the theme
  project's `anim_patch.py`), so no whole animation is shipped; the parts are in `romfs/clearpane/parts/`. The app
  shows what it built and left out before writing, and offers the parts when the full set doesn't fit the console.
  The install record has one entry per firmware (`ClearpaneRecord.*`, format 3; formats 1 and 2 still read): Remove
  deletes every install's files, a file is Clearpane's when it matches any install's hash, and installing again for a
  firmware deletes what its earlier install wrote and this one doesn't. The status page reads the boot guard's list and
  stored sets. While the guard's test switch is on, Clearpane sees firmware "test" as the guard does. Linux tests for
  both (`test/clearpane/`, CI job AppTests). "Remove the current theme" (Uninstall page) runs Clearpane's Remove first.
  The Themes, Download themes and Extract home menu pages aren't shown, and upstream's part previews
  (`romfs/preview/`) and `ThemeScreenshot.jpg` (screenshots with game box art) are gone. Fixes that also apply to
  upstream: `BflytPatcher::AddGroupNames` skips a group whose panes are missing and keeps adding the others, and
  `SzsPatcher::ApplyLayoutPatch` keeps a layout's edits when a group can't be added (they used to be dropped without a
  word); the patch page's HTTP error shows its code (`QlaunchPatchPage.cpp`). Credits name Clearpane's source, its
  author, the font's licence and the lock-screen patches; `readme.md` is Clearpane's; `THIRD-PARTY.md`;
  `romfs/clearpane/LICENSE.md` and `font/OFL.txt`; an issue template for console tests. Version 0.5.0, author
  ComradeYano.
- 2026-11-12, 0.5.1: the parts-only install read its list of parts through a destroyed temporary (a range-for over
  `Index().at("parts")`), so 0.5.0 found no parts on the console and wrote nothing. The list is now a named copy, an
  empty list is an error of its own, and "none of the parts could be built" names each part's reason.
- 2026-11-12, 1.0.0 (not published): the Clearpane page says when NXThemes Installer's lock-screen patch
  for this HOME Menu isn't on the SD card (it's fetched when the app starts, which can fail right after a restart or
  offline), and so does the Install question, since Install then leaves the lock screen as it is.
- 2026-12-23, 1.1.0, the first public release: two styles, dark and light, that follow System Settings > Themes.
  - **Data:** the patch set (`21.0.0.json`, format 3) has a delta per archive and style (`21.0.0/`, `21.0.0/light/`),
    the parts (`parts.json`, format 2) have both styles' files (`parts/`, `parts/light/`). The font, the small files and
    the fade patches are shared; the fade patches read the system's own theme colour, so they follow the setting too.
  - **Boot guard 2** (`CLEARPANE_GUARD:2=`): it also reads the setting at every start. A guard list has a `style` line
    (`clearpane-guard 2`), and a stored set is a firmware and a style (`/config/clearpane/sets/<hash>-dark/`,
    `<hash>-light/`). When the setting asks for the other style and its set is stored, the two change places: all or
    nothing, and a start that's cut off is finished by the next one. A version 1 list and a set named `<hash>` alone
    (1.0.0's) are dark.
  - **Install** builds every archive in both styles from the same original, writes the style the setting asks for in
    place and the other one into its stored set, each with its own list, in an order that leaves a console that starts
    after a power cut at any point (`ClearpaneInstall.cpp`, at the top). A file that's right already isn't written
    again. Another firmware's list or a damaged one that's still active is put aside first, as the guard would do it.
  - **Record** format 4: per firmware, the shared files and each style's (`ClearpaneRecord.*`; formats 1 to 3 still
    read).
  - **`ClearpaneYaz0.*`:** the same bytes as `Yaz0::Compress` at level 3, found with hash chains, so building two styles
    doesn't take twice as long.
  - **System Settings > Themes** says "Restart required after switching theme" in red under the two choices, in both
    styles. It's a text added to Settings' own archive, so only the full theme has it, and it's in English whatever the
    console's language.
  - **Dark** isn't quite 1.0.0's: the quick menu is less see-through (96% instead of 90%), the volume pop-up shows the
    empty part of its bar, the Album's empty selection circles are solid rings, Settings' list no longer shows dots
    under its last row, Connection Test sits clear of the sidebar, and the selected game's title and the lock-screen
    icons use the theme's own colours.
  - **Fixed from 1.0.0:** Install again dropped the lock-screen patch an earlier install had written (and so deleted
    it); Remove with "Keep them" deleted the HOME Menu folder's `version_hash.bin` beside a kept file, and NXThemes
    Installer's own module deletes a HOME Menu theme without one at the next start.
  - **Documents:** `readme.md` has pictures of both styles, drawn as the console shows them (two of the old ones showed a
    News page and a lock-screen clock that the theme doesn't have); the console-test template asks about both styles.
  - **Tests:** the guard's scenarios with a power cut after every step and a failure of every step
    (`ThemeSysmodule/test/common/`), and Install and Remove on a folder that stands in for the SD card, cut off at every
    write (`test/clearpane/install_tests.cpp`). Both run before every build.
