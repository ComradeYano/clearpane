// Added for Clearpane (2026-11-11): stage 3, install and remove the theme from the firmware's patch set.
#pragma once
#include <cstddef>
#include <string>

namespace Clearpane
{
	struct Status
	{
		bool Installed = false;     // a record of an install exists on the SD card
		bool Complete = false;      // ... and it finished
		std::string Firmware;       // the firmware it was installed for
		size_t Files = 0;
	};

	// The running firmware as "major.minor.micro"
	std::string RunningFirmware();

	// Whether this build carries a patch set for the running firmware
	bool HasPatchSet();

	// The record of the last install (SD:/config/clearpane/installed.json)
	Status ReadStatus();

	// Reads the originals on the console, checks them, builds every file in memory, then writes them all and the
	// record. Throws with a message if anything doesn't match, before writing. Returns a message for the user.
	std::string Install();

	// Deletes exactly the files in the record, then the folders that became empty, then the record.
	std::string Remove();
}
