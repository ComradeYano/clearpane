// Added for Clearpane (2026-11-11): stage 3, install and remove the theme from the firmware's patch set.
// Stage 4 (2026-11-11): the boot guard (ThemeSysmodule) and its list go in and out with the theme.
#pragma once
#include <cstddef>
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

	struct Status
	{
		bool Installed = false;     // a record of an install exists on the SD card
		bool Complete = false;      // ... and it finished
		std::string Firmware;       // the firmware it was installed for
		size_t Files = 0;

		GuardModule Guard = GuardModule::Missing;
		bool ListActive = false;         // the guard list is in place: the theme's files are in use
		std::string ListFirmware;        // the firmware the active list was made for
		bool ListMatches = false;        // ... which is the running firmware
		std::vector<std::string> Stored; // firmware of the sets the guard moved aside
		bool TestSwitch = false;         // the guard's test switch is on
		std::string LastBoot;            // the guard's result at the last boot
	};

	// The running firmware as "major.minor.micro"
	std::string RunningFirmware();

	// Whether this build carries a patch set for the running firmware
	bool HasPatchSet();

	// The record of the last install (SD:/config/clearpane/installed.json) and the boot guard's state
	Status ReadStatus();

	// Reads the originals on the console, checks them, builds every file in memory, then writes them all, the boot
	// guard and its list, and the record. Throws with a message if anything doesn't match, before writing. Returns a
	// message for the user.
	std::string Install();

	// Recorded files that aren't the ones Clearpane wrote any more (another theme or tool replaced them)
	std::vector<std::string> ChangedFiles();

	// Deletes the recorded files (changed ones only if deleteChanged), every set the boot guard stored, the guard and
	// its list, then the folders that became empty and the record, and puts back a boot module Install replaced.
	std::string Remove(bool deleteChanged);
}
