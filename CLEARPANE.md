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
