# Clearpane

Clearpane is a fork of [NXThemes Installer](https://github.com/exelix11/SwitchThemeInjector) by exelix, under the
same licence (GPL-2.0, see `LICENSE`). It's being built to install the Clearpane theme for the Nintendo Switch HOME
Menu and system apps with one button. Work in progress. Not affiliated with or endorsed by Nintendo or by exelix.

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
