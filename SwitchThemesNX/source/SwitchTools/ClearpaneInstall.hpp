// Added for Clearpane (2026-11-11): stage 3, install and remove the theme from the firmware's patch set.
// Stage 4 (2026-11-11): the boot guard (ThemeSysmodule) and its list go in and out with the theme.
// Stage 5 (2026-11-12): parts only on firmware without a patch set (ClearpaneParts); one record entry per firmware
// (ClearpaneRecord); the boot guard's test switch makes Clearpane see firmware "test" too; building is separate from
// writing, so the parts install can show what it built before anything is written.
// 1.1.0 (2026-12-23): two styles, dark and light. Install writes both: the one System Settings > Themes is set to goes in
// place, the other one into its stored set, and the boot guard swaps them at a restart after the setting changed.
#pragma once
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace Clearpane
{
	enum class GuardModule
	{
		Missing, // no boot module in atmosphere/contents/00FF007468656D65
		On,      // Clearpane's boot guard, started at every boot
		Off,     // Clearpane's boot guard without its boot2.flag: it doesn't start
		Other,   // another module there (NXThemes Installer's own): it only protects the HOME Menu
	};

	// What Install can do on this console
	enum class Kind
	{
		None,  // nothing (firmware too old, or nothing in this build fits)
		Full,  // the full theme from this firmware's patch set
		Parts, // the seven theme parts and the font only
	};

	// The firmware as Clearpane and the boot guard see it
	struct Identity
	{
		std::string Firmware; // "21.0.0"; "test" while the boot guard's test switch is on
		std::string Hash;     // its version hash as text; "clearpanetest" for the test switch
		bool Test = false;
	};

	struct InstallInfo
	{
		std::string Firmware;
		std::string Hash;
		std::string Kind; // "full" or "parts"
		bool Complete = false;
		size_t Files = 0; // in every style
	};

	// Styles are "dark" and "light" everywhere, as in the boot guard's lists; the system's names for them are Basic Dark
	// and Basic Light
	struct Status
	{
		bool Installed = false;          // a record of an install is on the SD card
		std::string RecordError;         // ... but it can't be read
		std::vector<InstallInfo> Installs;
		Identity Running;
		std::string SystemStyle;         // what System Settings > Themes is set to, "" if it couldn't be read

		GuardModule Guard = GuardModule::Missing;
		bool ListActive = false;         // the guard list is in place: its files are in use
		bool ListDamaged = false;        // ... but it isn't a whole list
		std::string ListFirmware;        // the firmware the active list was made for
		bool ListMatches = false;        // ... which is the running one
		std::string ListStyle;           // the style in place
		std::vector<std::string> StoredStyles; // the styles the guard keeps stored for the running firmware. Without an
		                                 // active list one of them comes back at a restart.
		std::vector<std::string> Stored; // firmware of the other sets the guard keeps, each once
		bool TestSwitch = false;         // the guard's test switch is on
		std::string LastBoot;            // the guard's result at the last boot
		bool LockPatchMissing = false;   // NXThemes Installer's HOME Menu patch for this build isn't on the SD card:
		                                 // Install would leave the lock screen as it is (1.0.0)
	};

	struct OutFile
	{
		std::string Path;
		std::vector<uint8_t> Data;
	};

	// One style's files: the layout archives and the HOME Menu's version_hash.bin, which can crash an app on another
	// firmware, so they're on the boot guard's list and move with it. Paths are their places in /atmosphere/contents/.
	struct StyleSet
	{
		std::string Style;
		std::vector<OutFile> Files;
		std::string List; // the boot guard's list for them
	};

	// Everything an install writes, built and checked in memory
	struct Prepared
	{
		Kind Type = Kind::None;
		Identity Id;
		std::vector<OutFile> Files;        // what the styles share: font, fade patches, flags, the boot guard itself
		std::vector<StyleSet> Styles;
		std::string Active;                // the style that goes in place; the others are stored
		std::vector<std::string> Themed;   // parts only: the screens built
		std::vector<std::string> Problems; // parts only: what was left out
		std::vector<std::string> Notes;    // for the user, e.g. the lock screen left as it is

		size_t FileCount() const
		{
			size_t n = Files.size();
			for (const auto& s : Styles)
				n += s.Files.size();
			return n;
		}
	};

	// This console's programs or files aren't the ones the patch set was made for: the full install can't be used
	struct MismatchError : std::runtime_error
	{
		using std::runtime_error::runtime_error;
	};

	// The console's firmware, "major.minor.micro"
	std::string RealFirmware();

	// The firmware as Clearpane and the boot guard see it: the real one, or "test" while the test switch is on
	Identity Running();

	// The style System Settings > Themes asks for: "dark" (Basic Dark) or "light" (Basic Light), "" if it can't be read
	std::string SystemStyle();

	// "Basic Dark" or "Basic Light"
	std::string SettingName(const std::string& style);

	// Whether this build carries a patch set for Running().Firmware
	bool HasPatchSet();

	// What Install can do here; when None, reason says why
	Kind Offer(std::string& reason);

	// The install record and the boot guard's state
	Status ReadStatus();

	std::string Sha256Hex(const std::vector<uint8_t>& data);

	// Reads and checks the originals and builds every file of both styles in memory; writes nothing (except NXThemes
	// Installer's lock-screen patch, which it writes at every start anyway). Throws MismatchError when the full set
	// doesn't fit this console, std::exception for anything else.
	Prepared Prepare(Kind kind);

	// Writes what Prepare built, in an order that leaves the console safe wherever it's cut off (the steps are in
	// ClearpaneInstall.cpp). Files another firmware's list still has in place go to its stored set first, as the boot
	// guard would do. Deletes files an earlier install put in place and this one doesn't, while they're unchanged. Returns
	// a message for the user.
	std::string Write(Prepared& p);

	// Recorded files in place that are no longer the ones Clearpane wrote (another theme or tool replaced them)
	std::vector<std::string> ChangedFiles();

	// Deletes every install's recorded files (changed ones only if deleteChanged), every set the boot guard stored,
	// the guard and its list, then the folders that became empty and the record, and puts back a boot module Install
	// replaced. Returns a message for the user.
	std::string Remove(bool deleteChanged);

#ifndef __SWITCH__
	// Stands in for System Settings > Themes where there's none (the Linux tests, the Windows build)
	extern std::string TestSystemStyle;
#endif
#ifdef CLEARPANE_TESTS
	// The Linux tests only (test/clearpane/install_tests.cpp): called before every change to the SD card, with what it's
	// about to touch. It can throw to cut the power there.
	extern void (*TestStep)(const char* what, const std::string& path);
#endif
}
