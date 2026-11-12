# Clearpane's theme data

This folder ships inside `Clearpane.nro` and holds the theme as Clearpane installs it:

- `<firmware>.json` and `<firmware>/`: a patch set. Per archive, a delta that copies from the console's own original
  and adds the theme's bytes, with the SHA-256 of the original and of the result; the screen-change colour patches
  (our own instructions); the font.
- `parts/`: the seven theme parts for firmware without a patch set: our layout JSON, backgrounds and icons, and the
  edit lists Clearpane applies to the console's own animations.
- `font/`: Inter, with `OFL.txt`.

No Nintendo file, whole or partial, is in here. The deltas carry only the theme's own bytes; a check on the PC
confirms that no stretch of an original is carried.

Licences, by ComradeYano unless noted:

- The theme's layouts, deltas, edit lists and patches: GPL-2.0-or-later.
- The art (the wallpaper and the backgrounds made from it, the applet icons): Creative Commons Attribution 4.0
  International (CC BY 4.0).
- Inter (`font/`): by The Inter Project Authors, under the SIL Open Font License 1.1 (`font/OFL.txt`). Clearpane's
  build changes only its line spacing and its name.

The theme's sources and the scripts that make these files: https://github.com/ComradeYano/clearpane-theme
