// Added for Clearpane (2026-11-11): stage 3, install and remove the theme from the firmware's patch set.
// Stage 4 (2026-11-11): the boot guard (ThemeSysmodule) and its list go in and out with the theme.
// Stage 5 (2026-11-12): parts only on firmware without a patch set (ClearpaneParts); one record entry per firmware
// (ClearpaneRecord); the boot guard's test switch makes Clearpane see firmware "test" too; building is separate from
// writing, so the parts install can show what it built before anything is written.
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
		size_t Files = 0;
	};

	struct Status
	{
		bool Installed = false;          // a record of an install is on the SD card
		std::string RecordError;         // ... but it can't be read
		std::vector<InstallInfo> Installs;
		Identity Running;

		GuardModule Guard = GuardModule::Missing;
		bool ListActive = false;         // the guard list is in place: its files are in use
		std::string ListFirmware;        // the firmware the active list was made for
		bool ListMatches = false;        // ... which is the running one
		bool StoredForRunning = false;   // the guard keeps a set for the running firmware: it comes back at a restart
		std::vector<std::string> Stored; // firmware of the other sets the guard keeps
		bool TestSwitch = false;         // the guard's test switch is on
		std::string LastBoot;            // the guard's result at the last boot
		bool LockPatchMissing = false;   // NXThemes Installer's HOME Menu patch for this build isn't on the SD card:
		                                 // Install would leave the lock screen as it is (1.0.0)
	};

	struct OutFile
	{
		std::string Path;
		std::vector<uint8_t> Data;
		bool Guard = false; // on the boot guard's list: moved aside when the console runs another firmware
	};

	// Everything an install writes, built and checked in memory
	struct Prepared
	{
		Kind Type = Kind::None;
		Identity Id;
		std::vector<OutFile> Files;
		std::string List;                  // the boot guard's list
		std::vector<std::string> Themed;   // parts only: the screens built
		std::vector<std::string> Problems; // parts only: what was left out
		std::vector<std::string> Notes;    // for the user, e.g. the lock screen left as it is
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

	// Whether this build carries a patch set for Running().Firmware
	bool HasPatchSet();

	// What Install can do here; when None, reason says why
	Kind Offer(std::string& reason);

	// The install record and the boot guard's state
	Status ReadStatus();

	std::string Sha256Hex(const std::vector<uint8_t>& data);

	// Reads and checks the originals and builds every file in memory; writes nothing (except NXThemes Installer's
	// lock-screen patch, which it writes at every start anyway). Throws MismatchError when the full set doesn't fit
	// this console, std::exception for anything else.
	Prepared Prepare(Kind kind);

	// Writes what Prepare built: the record first (unfinished), each file under a temporary name and renamed, the
	// guard's list, the record again (finished). Deletes the files an earlier install for this firmware wrote and this
	// one doesn't, while they're unchanged. Returns a message for the user.
	std::string Write(Prepared& p);

	// Recorded files in place that are no longer the ones Clearpane wrote (another theme or tool replaced them)
	std::vector<std::string> ChangedFiles();

	// Deletes every install's recorded files (changed ones only if deleteChanged), every set the boot guard stored,
	// the guard and its list, then the folders that became empty and the record, and puts back a boot module Install
	// replaced. Returns a message for the user.
	std::string Remove(bool deleteChanged);
}
