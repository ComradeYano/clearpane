// Added for Clearpane (2026-11-12): stage 5, the install record (SD:/config/clearpane/installed.json) with one entry per
// firmware. The boot guard keeps one set of the theme's files per firmware (emuMMC and sysMMC on different firmware,
// or after an update), so the record keeps every install's files: Remove deletes all of them, and a file counts as
// Clearpane's when it matches any install's hash for its path.
// 1.1.0 (2026-12-23): format 4. An install writes two styles, and the boot guard decides at every start which one is in
// /atmosphere/contents/ and which one waits in its stored set, so each entry keeps each style's files apart.
//
// Format 4:
//   {"format": 4, "app": "Clearpane", "guard": true,
//    "installs": [{"firmware": "21.0.0", "hash": "<version hash>", "kind": "full" | "parts", "complete": true,
//                  "app_version": "1.1.0", "files": [{"path": "sdmc:/...", "size": 1, "sha256": "..."}],
//                  "styles": {"dark": [<files>], "light": [<files>]}}]}
// "files" is what the styles share; a style's files are named by their place in /atmosphere/contents/ wherever they are.
// Formats 1 and 2 (Clearpane 0.3.0 and 0.4.0) held one install at the top level, format 3 (0.5.0 to 1.0.0) one per
// firmware, all with one list of files: their one style is dark, so its files read as styles.dark.
// Plain C++ and nlohmann/json, no libnx: the same code runs in the Linux tests (test/clearpane/).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ClearpaneRecord
{
	struct File
	{
		std::string Path;   // as Clearpane writes it ("sdmc:/atmosphere/...")
		uint64_t Size = 0;
		std::string Sha256; // lower-case hex; "" while the install is unfinished
	};

	struct Entry
	{
		std::string Firmware; // "21.0.0", or "test" under the boot guard's test switch
		std::string Hash;     // the firmware's version hash, as stamped on the guard list; "" if unknown (formats 1, 2)
		std::string Kind;     // "full" or "parts"
		bool Complete = false;
		std::string AppVersion;
		std::vector<File> Files;                         // what the styles share
		std::map<std::string, std::vector<File>> Styles; // "dark", "light": the files the boot guard moves with the style
	};

	struct Record
	{
		std::vector<Entry> Entries;
	};

	// Reads formats 1 to 4. oldHash: the version hash to give a format 1 or 2 install ("" if unknown). Throws
	// std::exception on a record it can't read.
	Record Parse(const std::string& json, const std::string& oldHash);

	// Format 4, one file per line
	std::string Serialize(const Record& r);

	// The entry for a firmware: the same hash, or the same firmware name when either hash is unknown
	const Entry* Find(const Record& r, const std::string& firmware, const std::string& hash);

	// Puts e in place of the entry for its firmware, or adds it. Returns the files the replaced entry listed whose paths
	// e doesn't list and no other entry does: what an install over an earlier one for the same firmware leaves behind.
	std::vector<File> Replace(Record& r, const Entry& e);

	// Every path in the record, each once, in the order first seen
	std::vector<std::string> Paths(const Record& r);

	// How many files an install wrote, in every style
	size_t FileCount(const Entry& e);

	// Whether a file at this path with this SHA-256 is one Clearpane wrote: an entry lists the path with that hash in any
	// style, or only unfinished entries list it (no hash to compare). False for a path no entry lists.
	bool IsOurs(const Record& r, const std::string& path, const std::string& sha256);

	// Whether the boot guard moves this file with its style: a title's layout archives and the HOME Menu's
	// version_hash.bin, which is what every version of Clearpane has put on the guard's list
	bool IsStyleFile(const std::string& path);

	// Whether this is a style's name: "dark" or "light"
	bool IsStyle(const std::string& name);

	// Lower-case
	std::string Lower(std::string s);
}
