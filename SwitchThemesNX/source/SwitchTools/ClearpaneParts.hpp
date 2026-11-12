// Added for Clearpane (2026-11-12): stage 5, the parts-only install for firmware without a patch set. The seven theme
// parts (HOME Menu with its dialogs, lock screen, All Software, Settings, News, User page, Player Select) are built on
// the console from this firmware's own archives, with NXThemes Installer's theme engine (the steps of
// NxEntry::DoInstall, without its dialogs), then ClearpaneAnim applies the theme's animation edits. The parts in this
// build (romfs:/clearpane/parts/, written by scripts/patchset.py in the theme project) carry our layout JSON, the
// backgrounds, the icons and the edit lists, never whole animations.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace ClearpaneParts
{
	struct BuiltFile
	{
		std::string Path;          // sdmc:/atmosphere/contents/<title>/romfs/lyt/<archive>
		std::vector<uint8_t> Data; // compressed the way NXThemes Installer writes themes
	};

	struct Result
	{
		std::vector<BuiltFile> Files;
		std::vector<std::string> Themed;   // the screens built, e.g. "Settings"
		std::vector<std::string> Problems; // one line per screen with changes left out or not built
		int LeftOut = 0;                   // changes left out because they don't fit this firmware
		bool LockSkipped = false;          // the lock screen wasn't built: its HOME Menu patch isn't installed
	};

	// Whether this build carries the parts
	bool Available();

	// The font the parts install with: its file under romfs:/clearpane/ and SHA-256
	void Font(std::string& file, std::string& sha256);

	// Builds every part from this console's archives. Throws std::exception when no part could be built.
	Result Build(bool lockPatchOk);
}
