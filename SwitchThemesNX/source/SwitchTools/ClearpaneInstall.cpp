// Added for Clearpane (2026-11-11): stage 3, install and remove the theme from the firmware's patch set
// (romfs:/clearpane/<firmware>.json and its deltas, written by scripts/patchset.py in the theme project).
//
// Install: for every program in the set, check its build ID and read Nintendo's original archives from this console
// (the reader "Extract home menu" uses); check each original's size and SHA-256; decompress it, apply our delta
// (copy from the original / our bytes / fill), check the result's size and SHA-256, compress it the way the
// installer compresses themes (Yaz0 level 3, alignment field from the set). Only when every file is built does it
// write: the record first (marked unfinished), then each file under a temporary name and renamed into place, then the
// record again (finished, with every file's hash). The fade patches, the font and the small files NXThemes Installer
// writes next to a theme (fsmitm.flag, version_hash.bin) go in the same way. The lock-screen archive is only written
// when the installer's own HOME Menu patch is in place (without it the HOME Menu crashes at boot).
// Remove: deletes exactly the recorded files, then the folders that became empty, then the record.
//
// Stage 4 (2026-11-11): the boot guard. Install also writes the boot module (ThemeSysmodule, built from this fork with
// Clearpane's guard; it takes the place of NXThemes Installer's own, which is kept for Remove to put back) and, last,
// the guard list (/config/clearpane/guard.txt: the running firmware's version hash and the files that can crash an app
// on another firmware). At every boot the module moves those files to /config/clearpane/sets/<hash>/ when the
// firmware differs, and back when it matches again (ThemeSysmodule/source/guard.c). Remove also deletes the module,
// the list and every stored set, and only deletes a recorded file that's still the one Clearpane wrote unless told to.
//
// Stage 5 (2026-11-12): firmware without a patch set gets the parts only (ClearpaneParts: the seven theme parts built
// on the console, and the font), also when the full set's checks fail. The record keeps one entry per firmware
// (ClearpaneRecord): a file is Clearpane's when it matches any entry's hash for its path, and Remove deletes them all.
// Installing again for a firmware deletes the files its earlier install wrote and this one doesn't (a rename, say)
// while they're unchanged. While the boot guard's test switch is on, Clearpane sees firmware "test" (hash
// "clearpanetest") as the guard does, so the switch stands in for a firmware update. The status comes from the guard's
// files (its active list and stored sets) rather than from the record. Building and writing are separate steps.
//
// 1.1.0 (2026-12-23): two styles, dark and light, that follow System Settings > Themes (design/proposals/LightStyle.md in
// the theme project, section 1). Every archive is built twice from the same original. The style the setting asks for goes
// into /atmosphere/contents/ with its list, the other one into its stored set (/config/clearpane/sets/<hash>-<style>/)
// with its own; at a restart the boot guard swaps them if the setting changed. Write()'s order, so that a power cut or a
// full SD card at any point leaves a console that starts, whatever firmware it runs next:
//   1. Files another firmware's list still has in place go to their stored set, as the boot guard would do it.
//   2. Files in place that this install doesn't put there are deleted, then the record is saved: unfinished, with every
//      path.
//   3. The boot guard, before any list only the new one can read.
//   4. The sets stored for this firmware (older than what's written now) are deleted, each one's list first.
//   5. The active list, before the files it names: a list without its files does no harm, files without a list could
//      stop an app from starting after a firmware update.
//   6. The shared files and the active style's.
//   7. The other style's files, then its list: a set without a list doesn't count as installed.
//   8. The record again, finished, with every file's hash.
// A file that's right already isn't written again. Remove() goes the other way: the stored sets, the archives, the shared
// files, the boot guard, and the record last.
#include "ClearpaneInstall.hpp"
#include "ClearpaneParts.hpp"
#include "ClearpaneRecord.hpp"
#include "ClearpaneYaz0.hpp"
#include "hactool.hpp"
#include "PatchMng.hpp"
#include "../Dialogs.hpp"
#include "../fs.hpp"
#include "../Version.hpp"
#include "../Platform/PlatformFs.hpp"
#include "../SwitchThemesCommon/Common.hpp"
#include "../SwitchThemesCommon/json.hpp"
#include "../SwitchThemesCommon/SarcLib/Yaz0.hpp"
#include "../SwitchThemesCommon/Fonts/TTF.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <zlib.h>

#ifdef __SWITCH__
#include <switch.h>
#else
#include <mbedtls/sha256.h>
#endif

using json = nlohmann::json;
using Clearpane::Kind;

namespace
{
	const std::string RecordDir = SD_PREFIX "/config/clearpane/";
	const std::string RecordPath = RecordDir + "installed.json";
	const std::string GuardListPath = RecordDir + "guard.txt";
	const std::string GuardSetsDir = RecordDir + "sets/";
	const std::string GuardSwitchPath = RecordDir + "guard-test-mismatch";
	const std::string GuardLogPath = RecordDir + "guard.log";
	const std::string ReplacedDir = RecordDir + "replaced-module/";
	const std::string QlaunchTid = "0100000000001000";
	const std::string ModuleTid = "00FF007468656D65";
	const std::string GuardMarker = "CLEARPANE_GUARD:";
	// The first version of the guard that knows styles
	const int GuardWithStyles = 2;
	// Where the guard puts a damaged list's files (GUARD_DAMAGED in guard.h); nothing brings them back from there
	const std::string DamagedSet = "damaged";
	// The firmware the boot guard's test switch pretends to run (ThemeSysmodule/source/guard.h, GUARD_TEST_HASH)
	const std::string TestFirmware = "test";
	const std::string TestHash = "clearpanetest";
	// Our layouts target the theme engine's newest HOME Menu level: 20.0 and later
	const unsigned MinMajor = 20;

	std::string Hex(const uint8_t* data, size_t len)
	{
		static const char digits[] = "0123456789abcdef";
		std::string s;
		s.reserve(len * 2);
		for (size_t i = 0; i < len; i++)
		{
			s.push_back(digits[data[i] >> 4]);
			s.push_back(digits[data[i] & 0xF]);
		}
		return s;
	}

	bool StartsWith(const std::string& s, const std::string& prefix)
	{
		return s.compare(0, prefix.size(), prefix) == 0;
	}

	std::string SetPath(const std::string& firmware)
	{
		return std::string(ASSET("clearpane/")) + firmware + ".json";
	}

	json LoadJson(const std::string& path)
	{
		const auto raw = fs::OpenFile(path);
		return json::parse(std::string(raw.begin(), raw.end()));
	}

	// A text file's lines, without line ends; none if it can't be read
	std::vector<std::string> ReadLines(const std::string& path)
	{
		std::vector<std::string> lines;
		try
		{
			if (!fs::Exists(path))
				return lines;
			const auto raw = fs::OpenFile(path);
			std::string cur;
			for (const auto c : raw)
			{
				if (c == '\n')
				{
					lines.push_back(cur);
					cur.clear();
				}
				else if (c != '\r')
					cur.push_back((char)c);
			}
			if (!cur.empty())
				lines.push_back(cur);
		}
		catch (const std::exception&)
		{
		}
		return lines;
	}

	// "sdmc:/atmosphere/..." -> "/atmosphere/...": the boot guard opens the SD card directly
	std::string SdPath(const std::string& p)
	{
		const std::string prefix = SD_PREFIX;
		return StartsWith(p, prefix) ? p.substr(prefix.size()) : p;
	}

	std::string ModuleDir()
	{
		return fs::path::FsMitmFolder() + ModuleTid + "/";
	}

	// The version of Clearpane's boot guard in a boot module ("CLEARPANE_GUARD:2="); 0 for any other module
	int GuardVersion(const std::vector<uint8_t>& nsp)
	{
		auto it = std::search(nsp.begin(), nsp.end(), GuardMarker.begin(), GuardMarker.end());
		if (it == nsp.end())
			return 0;
		int version = 0;
		for (it += (long)GuardMarker.size(); it != nsp.end() && *it >= '0' && *it <= '9' && version < 1000; ++it)
			version = version * 10 + (*it - '0');
		return version;
	}

	// Whether another boot module was put in the place of Clearpane's guard
	bool OtherModule()
	{
		const std::string nsp = ModuleDir() + "exefs.nsp";
		return fs::Exists(nsp) && GuardVersion(fs::OpenFile(nsp)) == 0;
	}

	// The running firmware's version hash as text (the boot guard compares the same bytes)
	std::string RealHash()
	{
		std::string h;
		for (const auto c : hos::VersionHash)
		{
			if (!c)
				break;
			h.push_back((char)c);
		}
		return h;
	}

	bool HashUsable(const std::string& h)
	{
		if (h.empty() || h.size() > 64)
			return false;
		for (const char c : h)
			if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
				return false;
		return true;
	}

	// The boot guard's rule (path_ok in ThemeSysmodule/source/guard.c): a list only names files under
	// /atmosphere/contents/<title>/, never the guard's own folder, and can't lead anywhere else
	bool ListPathOk(const std::string& p)
	{
		const std::string prefix = "/atmosphere/contents/";
		if (p.size() >= 256 || p.size() < prefix.size() + 18 || !StartsWith(p, prefix) || p[prefix.size() + 16] != '/' ||
			p.back() == '/')
			return false;
		const std::string title = ClearpaneRecord::Lower(p.substr(prefix.size(), 16));
		if (title.find_first_not_of("0123456789abcdef") != std::string::npos || title == ClearpaneRecord::Lower(ModuleTid))
			return false;
		for (const char c : p)
			if (c < 0x20 || c > 0x7e || std::strchr("\\:*?\"<>|", c))
				return false;
		const std::string s = p + "/";
		return s.find("//") == std::string::npos && s.find("/./") == std::string::npos && s.find("/../") == std::string::npos;
	}

	// A guard list as the boot guard reads it (the format is in ThemeSysmodule/source/guard.h)
	struct GuardListInfo
	{
		bool Ok = false; // whole; otherwise the guard calls it damaged
		std::string Hash, Firmware, Style;
		std::vector<std::string> Paths; // "/atmosphere/contents/..."
	};

	GuardListInfo ReadGuardList(const std::string& path)
	{
		GuardListInfo l;
		const auto lines = ReadLines(path);
		const bool first = !lines.empty() && lines[0] == "clearpane-guard 1"; // Clearpane 1.0.0's: its one style is dark
		size_t i = 1;
		const auto field = [&](const std::string& name) {
			return i < lines.size() && StartsWith(lines[i], name + " ") ? lines[i++].substr(name.size() + 1) : std::string();
		};
		l.Hash = field("hash");
		l.Firmware = field("firmware");
		l.Style = first ? "dark" : field("style");
		l.Ok = (first || (!lines.empty() && lines[0] == "clearpane-guard 2")) && HashUsable(l.Hash) &&
			ClearpaneRecord::IsStyle(l.Style) && lines.back() == "end";
		for (; i + 1 < lines.size(); i++)
		{
			if (ListPathOk(lines[i]))
				l.Paths.push_back(lines[i]);
			else
				l.Ok = false;
		}
		return l;
	}

	// version_hash.bin for this identity: the firmware's 64-byte version hash, or the test switch's stamp
	std::vector<uint8_t> VersionHashFile(const Clearpane::Identity& id)
	{
		if (!id.Test)
			return std::vector<uint8_t>(hos::VersionHash.begin(), hos::VersionHash.end());
		std::vector<uint8_t> v(hos::VersionHash.size(), 0);
		std::memcpy(v.data(), TestHash.data(), TestHash.size());
		return v;
	}

	uint32_t ReadU32(const std::vector<uint8_t>& d, size_t& p)
	{
		if (p + 4 > d.size())
			throw std::runtime_error("truncated delta");
		uint32_t v;
		std::memcpy(&v, d.data() + p, 4);
		p += 4;
		return v;
	}

	// The delta format is described in scripts/patchset.py (theme project): "CPDZ", raw length, zlib(raw);
	// raw = "CPD1", original size, result size, then COPY (1) / ADD (2) / FILL (3) operations until 0.
	std::vector<uint8_t> ApplyDelta(const std::vector<uint8_t>& orig, const std::vector<uint8_t>& cpd)
	{
		if (cpd.size() < 8 || std::memcmp(cpd.data(), "CPDZ", 4) != 0)
			throw std::runtime_error("not a delta file");
		size_t p = 4;
		const uint32_t rawLen = ReadU32(cpd, p);
		std::vector<uint8_t> raw(rawLen);
		uLongf outLen = rawLen;
		if (uncompress(raw.data(), &outLen, cpd.data() + 8, (uLong)(cpd.size() - 8)) != Z_OK || outLen != rawLen)
			throw std::runtime_error("delta file damaged");

		if (raw.size() < 12 || std::memcmp(raw.data(), "CPD1", 4) != 0)
			throw std::runtime_error("unknown delta format");
		p = 4;
		const uint32_t origLen = ReadU32(raw, p);
		const uint32_t resLen = ReadU32(raw, p);
		if (origLen != orig.size())
			throw std::runtime_error("the original's size doesn't match the delta");

		std::vector<uint8_t> out;
		out.reserve(resLen);
		while (true)
		{
			if (p >= raw.size())
				throw std::runtime_error("truncated delta");
			const uint8_t op = raw[p++];
			if (op == 0)
				break;
			if (op == 1)
			{
				const uint32_t src = ReadU32(raw, p);
				const uint32_t len = ReadU32(raw, p);
				if ((uint64_t)src + len > orig.size())
					throw std::runtime_error("delta copies past the original's end");
				out.insert(out.end(), orig.begin() + src, orig.begin() + src + len);
			}
			else if (op == 2)
			{
				const uint32_t len = ReadU32(raw, p);
				if ((uint64_t)p + len > raw.size())
					throw std::runtime_error("truncated delta");
				out.insert(out.end(), raw.begin() + p, raw.begin() + p + len);
				p += len;
			}
			else if (op == 3)
			{
				if (p >= raw.size())
					throw std::runtime_error("truncated delta");
				const uint8_t value = raw[p++];
				const uint32_t len = ReadU32(raw, p);
				out.insert(out.end(), (size_t)len, value);
			}
			else
				throw std::runtime_error("unknown delta operation");

			if (out.size() > resLen)
				throw std::runtime_error("delta result too long");
		}
		if (out.size() != resLen || p != raw.size())
			throw std::runtime_error("delta result has the wrong size");
		return out;
	}

	// Every change to the SD card announces itself here, so the Linux tests can cut the power at any of them
	void Step([[maybe_unused]] const char* what, [[maybe_unused]] const std::string& path)
	{
#ifdef CLEARPANE_TESTS
		if (Clearpane::TestStep)
			Clearpane::TestStep(what, path);
#endif
	}

	// Whether a file is there already with exactly these bytes
	bool HasBytes(const std::string& path, const std::vector<uint8_t>& data)
	{
		std::error_code ec;
		if (!std::filesystem::is_regular_file(path, ec) || std::filesystem::file_size(path, ec) != data.size())
			return false;
		try
		{
			return fs::OpenFile(path) == data;
		}
		catch (const std::exception&)
		{
			return false; // it can't be read, so it's written again
		}
	}

	// Write to a temporary name, check every byte went out, then replace the file. One that's right already stays as it
	// is, so installing again doesn't take the boot guard away, not even for a moment.
	void WriteFileChecked(const std::string& path, const std::vector<uint8_t>& data)
	{
		const std::string tmp = path + ".cptmp";
		if (HasBytes(path, data))
		{
			std::error_code ec;
			std::filesystem::remove(tmp, ec); // from an install that was cut off
			return;
		}
		Step("create", path);
		std::filesystem::create_directories(std::filesystem::path(path).parent_path());
		FILE* f = fopen(tmp.c_str(), "wb");
		if (!f)
			throw std::runtime_error("Can't create " + tmp);
		bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
		ok = fflush(f) == 0 && ok;
		ok = fclose(f) == 0 && ok;
		if (!ok)
		{
			remove(tmp.c_str());
			throw std::runtime_error("Writing " + path + " failed (is the SD card full?)");
		}
		if (std::filesystem::exists(path))
		{
			Step("replace", path);
			remove(path.c_str());
		}
		Step("rename", path);
		if (rename(tmp.c_str(), path.c_str()) != 0)
			throw std::runtime_error("Can't rename " + tmp + " to " + path);
	}

	void WriteFileChecked(const std::string& path, const std::string& text)
	{
		WriteFileChecked(path, std::vector<uint8_t>(text.begin(), text.end()));
	}

	// A file or an empty folder
	void DeleteItem(const std::string& path)
	{
		Step("delete", path);
		std::error_code ec;
		std::filesystem::remove(path, ec);
		if (ec)
			throw std::runtime_error("Can't delete " + path);
	}

	// Moves a file, over an older one if there is one
	void MoveItem(const std::string& from, const std::string& to)
	{
		std::error_code ec;
		Step("move", from);
		std::filesystem::create_directories(std::filesystem::path(to).parent_path(), ec);
		if (std::filesystem::exists(to, ec))
			DeleteItem(to);
		Step("rename", to);
		if (rename(from.c_str(), to.c_str()) != 0)
			throw std::runtime_error("Can't move " + from + " to " + to + ". Restart the console, then try again.");
	}

	// What's in a folder, by full path: its files and its folders
	void ListFolder(const std::string& dir, std::vector<std::string>& files, std::vector<std::string>& folders)
	{
		std::error_code ec;
		if (!std::filesystem::is_directory(dir, ec))
			return;
		for (const auto& e : std::filesystem::directory_iterator(dir))
			(e.is_directory(ec) ? folders : files).push_back(dir + "/" + e.path().filename().string());
	}

	// Every file in a folder and the folders in it
	void ListTree(const std::string& dir, std::vector<std::string>& files)
	{
		std::vector<std::string> folders;
		ListFolder(dir, files, folders);
		for (const auto& f : folders)
			ListTree(f, files);
	}

	// Deletes a folder with everything in it, if it's there
	void DeleteTree(const std::string& dir)
	{
		std::error_code ec;
		if (!std::filesystem::is_directory(dir, ec))
			return;
		std::vector<std::string> files, folders;
		ListFolder(dir, files, folders);
		for (const auto& f : files)
			DeleteItem(f);
		for (const auto& f : folders)
			DeleteTree(f);
		DeleteItem(dir);
	}

	// Deletes a stored set. Its list goes first: if this is cut off, the guard sees no set in what's left.
	void DeleteSet(const std::string& dir)
	{
		if (fs::Exists(dir + "/guard.txt"))
			DeleteItem(dir + "/guard.txt");
		DeleteTree(dir);
	}

	// One style's list for the boot guard (the format is in ThemeSysmodule/source/guard.h)
	std::string GuardList(const Clearpane::Identity& id, const std::string& style, const std::vector<Clearpane::OutFile>& outs)
	{
		std::string s = "clearpane-guard 2\nhash " + id.Hash + "\nfirmware " + id.Firmware + "\nstyle " + style + "\n";
		for (const auto& o : outs)
		{
			const std::string p = SdPath(o.Path);
			if (!ListPathOk(p))
				throw std::runtime_error("Internal error: " + p + " can't go on the boot guard's list. Nothing was written.");
			s += p + "\n";
		}
		return s + "end\n";
	}

	// Keeps a copy of a boot module that isn't Clearpane's (NXThemes Installer's own), so Remove can put it back
	void KeepReplacedModule()
	{
		const std::string dir = ModuleDir();
		if (!fs::Exists(dir + "exefs.nsp"))
			return;
		const auto nsp = fs::OpenFile(dir + "exefs.nsp");
		if (GuardVersion(nsp) > 0)
			return;
		DeleteTree(RecordDir + "replaced-module");
		WriteFileChecked(ReplacedDir + "exefs.nsp", nsp);
		if (fs::Exists(dir + "toolbox.json"))
			WriteFileChecked(ReplacedDir + "toolbox.json", fs::OpenFile(dir + "toolbox.json"));
		if (fs::Exists(dir + "flags/boot2.flag"))
			WriteFileChecked(ReplacedDir + "boot2.flag", fs::OpenFile(dir + "flags/boot2.flag"));
	}

	// Removes a file's parent folders while they're empty, up to (not including) the folders every SD card has. One that's
	// gone already doesn't end it: an attempt that was cut off can have left the empty folder it was in.
	void RemoveEmptyParents(const std::string& file)
	{
		const std::vector<std::string> stop = {
			SD_PREFIX "/atmosphere/contents", SD_PREFIX "/atmosphere/exefs_patches", SD_PREFIX "/atmosphere",
			SD_PREFIX "/config", SD_PREFIX, SD_PREFIX "/" };
		std::filesystem::path dir = std::filesystem::path(file).parent_path();
		for (int depth = 0; depth < 8 && !dir.empty(); depth++)
		{
			const std::string s = dir.string();
			if (std::find(stop.begin(), stop.end(), s) != stop.end())
				break;
			std::error_code ec;
			if (std::filesystem::exists(dir, ec))
			{
				if (!std::filesystem::is_directory(dir, ec) || !std::filesystem::is_empty(dir, ec))
					break;
				Step("delete", s);
				std::filesystem::remove(dir, ec);
				if (ec)
					break;
			}
			dir = dir.parent_path();
		}
	}

	// A set in the boot guard's keeping: the files of another firmware, or of the style that isn't in use
	struct StoredSet
	{
		std::string Folder, Dir; // "<hash>-<style>", or "<hash>" from Clearpane 1.0.0; and its full path
		GuardListInfo List;

		// Whether the guard would bring it back: a whole list, in the folder it belongs in
		bool Usable() const
		{
			const std::string folder = ClearpaneRecord::Lower(Folder), hash = ClearpaneRecord::Lower(List.Hash);
			return List.Ok && (folder == hash + "-" + List.Style || (folder == hash && List.Style == "dark"));
		}
	};

	std::vector<StoredSet> StoredSets()
	{
		std::vector<std::string> files, folders;
		ListFolder(RecordDir + "sets", files, folders);
		std::vector<StoredSet> sets;
		for (const auto& dir : folders)
			sets.push_back({ dir.substr(dir.find_last_of('/') + 1), dir, ReadGuardList(dir + "/guard.txt") });
		return sets;
	}

	// The version hash a format 1 or 2 record's install had: the one on the guard list made for its firmware, active
	// or stored
	std::string HashForFirmware(const std::string& firmware)
	{
		const auto active = ReadGuardList(GuardListPath);
		if (active.Ok && active.Firmware == firmware)
			return active.Hash;
		for (const auto& set : StoredSets())
			if (set.List.Ok && set.List.Firmware == firmware)
				return set.List.Hash;
		return "";
	}

	bool ListIsFor(const GuardListInfo& l, const Clearpane::Identity& id)
	{
		return l.Ok && ClearpaneRecord::Lower(l.Hash) == ClearpaneRecord::Lower(id.Hash);
	}

	// An active list that isn't for this firmware, or that's damaged, still names files in place: the boot guard hasn't
	// run since the firmware changed, or can't. They go to their stored set and the list follows them, as the guard does
	// it. Otherwise the new list would replace theirs, and the files only the old one names would stay behind unguarded.
	void PutAsideOtherList(const Clearpane::Identity& id)
	{
		if (!fs::Exists(GuardListPath))
			return;
		const auto l = ReadGuardList(GuardListPath);
		if (ListIsFor(l, id))
			return;
		const std::string sd = SD_PREFIX, set = GuardSetsDir + (l.Ok ? l.Hash + "-" + l.Style : DamagedSet);
		for (const auto& p : l.Paths)
		{
			std::error_code ec;
			if (std::filesystem::is_regular_file(sd + p, ec))
				MoveItem(sd + p, set + p);
		}
		for (const auto& p : l.Paths)
			RemoveEmptyParents(sd + p);
		MoveItem(GuardListPath, set + "/guard.txt");
	}

	// A power cut while the record was being replaced can leave the new one under its temporary name only
	void RecoverRecord()
	{
		const std::string tmp = RecordPath + ".cptmp";
		if (fs::Exists(RecordPath) || !fs::Exists(tmp))
			return;
		try
		{
			const auto raw = fs::OpenFile(tmp);
			ClearpaneRecord::Parse(std::string(raw.begin(), raw.end()), "");
		}
		catch (const std::exception&)
		{
			return; // cut off while it was being written, before the first install wrote anything else
		}
		Step("rename", RecordPath);
		rename(tmp.c_str(), RecordPath.c_str());
	}

	// The record (an empty one when there's none). Throws when there is one it can't read.
	ClearpaneRecord::Record LoadRecord()
	{
		if (!fs::Exists(RecordPath))
			return {};
		const auto raw = fs::OpenFile(RecordPath);
		const std::string text(raw.begin(), raw.end());
		const json j = json::parse(text);
		const std::string oldHash = j.value("format", 0) < 3 ? HashForFirmware(j.value("firmware", std::string())) : "";
		return ClearpaneRecord::Parse(text, oldHash);
	}

	ClearpaneRecord::Record LoadRecordForWriting()
	{
		try
		{
			return LoadRecord();
		}
		catch (const std::exception& ex)
		{
			throw std::runtime_error(std::string("Clearpane's install record (SD:/config/clearpane/installed.json) can't be "
				"read: ") + ex.what() + ". Nothing was written.");
		}
	}

	void SaveRecord(const ClearpaneRecord::Record& r)
	{
		WriteFileChecked(RecordPath, ClearpaneRecord::Serialize(r));
	}

	ClearpaneRecord::Entry MakeEntry(const Clearpane::Prepared& p, bool complete)
	{
		const auto files = [&](const std::vector<Clearpane::OutFile>& outs) {
			std::vector<ClearpaneRecord::File> list;
			for (const auto& f : outs)
				list.push_back({ f.Path, f.Data.size(), complete ? Clearpane::Sha256Hex(f.Data) : std::string() });
			return list;
		};
		ClearpaneRecord::Entry e;
		e.Firmware = p.Id.Firmware;
		e.Hash = ClearpaneRecord::Lower(p.Id.Hash);
		e.Kind = p.Type == Kind::Parts ? "parts" : "full";
		e.Complete = complete;
		e.AppVersion = Version::Number;
		e.Files = files(p.Files);
		for (const auto& s : p.Styles)
			e.Styles[s.Style] = files(s.Files);
		return e;
	}

	// What every install starts with
	struct Base
	{
		std::vector<uint8_t> Module; // the boot guard
		std::string LockPath;        // NXThemes Installer's lock-screen patch for this HOME Menu
		bool LockOk = false;         // ... is in place
		bool LockOurs = false;       // ... because an install of Clearpane wrote it, so it goes in the record
	};

	// Checks that the boot guard can be installed for this firmware and the record can be read, then sees to the lock
	// screen's patch: it needs NXThemes Installer's HOME Menu patch on firmware 9.0.0 and later (stock behaviour; the
	// installer also writes it at every start when it has one for this HOME Menu)
	Base StartInstall(const Clearpane::Identity& id)
	{
		Base b;
		if (!HashUsable(id.Hash))
			throw std::runtime_error("The boot guard can't use this firmware's version hash. Nothing was written.");
		b.Module = fs::OpenFile(ASSET("sysmodule/ThemeSysmodule.nsp"));
		if (GuardVersion(b.Module) < GuardWithStyles)
			throw std::runtime_error("This build of Clearpane has no boot guard. Nothing was written.");
		const auto recorded = ClearpaneRecord::Paths(LoadRecordForWriting());

		b.LockPath = fs::path::CfwFolder() + "exefs_patches/NxThemesInstaller/" + PatchMng::QlaunchBuildId() + ".ips";
		const bool existed = fs::Exists(b.LockPath);
		b.LockOk = PatchMng::EnsureInstalled() == PatchMng::InstallResult::Ok;
		// An earlier install's stays recorded: 1.0.0 dropped it when installing again, which deleted it
		b.LockOurs = b.LockOk && fs::Exists(b.LockPath) &&
			(!existed || std::find(recorded.begin(), recorded.end(), b.LockPath) != recorded.end());
		return b;
	}

	const char* LockSkippedNote =
		"The lock screen was left as it is: its HOME Menu patch for this firmware isn't installed. The \"Themes patches\" "
		"page can download it; then install again.";

	// The files every install writes besides the theme's archives: the font (as NXThemes Installer installs a .ttf),
	// the small files it writes next to a theme, its lock-screen patch if Clearpane wrote it, and the boot guard
	void AddCommonFiles(Clearpane::Prepared& p, const std::string& fontFile, const std::string& fontSha, const Base& base)
	{
		DisplayLoading("Preparing the font...");
		const auto ttf = fs::OpenFile(std::string(ASSET("clearpane/")) + fontFile);
		if (Clearpane::Sha256Hex(ttf) != ClearpaneRecord::Lower(fontSha))
			throw std::runtime_error("The font in this build is damaged. Nothing was written.");
		p.Files.push_back({ fs::path::RomfsFolder("0100000000000811") + "nintendo_udsg-r_std_003.bfttf",
			SwitchThemesCommon::TTF::ConvertToBFTTF(ttf) });
		p.Files.push_back({ fs::path::RomfsFolder("0100000000000039") + "dummy.bin", { 0x36, 0x36, 0x36 } });
		for (const char* flagTid : { "0100000000001000", "0100000000001013", "0100000000001007", "0100000000000811", "0100000000000039" })
			p.Files.push_back({ fs::path::FsMitmFolder() + flagTid + "/fsmitm.flag", {} });
		if (base.LockOurs)
			p.Files.push_back({ base.LockPath, fs::OpenFile(base.LockPath) });

		// The boot guard, in the place of NXThemes Installer's update-detection module
		p.Files.push_back({ ModuleDir() + "exefs.nsp", base.Module });
		p.Files.push_back({ ModuleDir() + "toolbox.json", fs::OpenFile(ASSET("sysmodule/toolbox.json")) });
		p.Files.push_back({ ModuleDir() + "flags/boot2.flag", { 'a' } });
	}

	// Once a style's archives are built: its version_hash.bin and its list. And which style goes in place: the one the
	// system setting asks for; if that can't be read, the one that's there now.
	void FinishStyles(Clearpane::Prepared& p)
	{
		for (auto& s : p.Styles)
		{
			// version_hash.bin moves with the HOME Menu's files, so NXThemes Installer's own check (which the guard keeps)
			// always sees a consistent folder
			s.Files.push_back({ fs::path::FsMitmFolder() + QlaunchTid + "/version_hash.bin", VersionHashFile(p.Id) });
			s.List = GuardList(p.Id, s.Style, s.Files);
		}

		p.Active = Clearpane::SystemStyle();
		if (p.Active.empty())
			p.Active = ReadGuardList(GuardListPath).Style;
		if (std::none_of(p.Styles.begin(), p.Styles.end(), [&](const Clearpane::StyleSet& s) { return s.Style == p.Active; }))
			p.Active = p.Styles.at(0).Style;
	}

	Clearpane::Prepared PrepareFull()
	{
		Clearpane::Prepared p;
		p.Type = Kind::Full;
		p.Id = Clearpane::Running();
		if (!Clearpane::HasPatchSet())
			throw std::runtime_error("This version of Clearpane has no full set for firmware " + p.Id.Firmware + ".");
		const json set = LoadJson(SetPath(p.Id.Firmware));
		if (set.value("format", 0) != 3)
			throw std::runtime_error("The patch set for " + p.Id.Firmware + " has an unknown format.");
		const Base base = StartInstall(p.Id);
		for (const char* style : { "dark", "light" })
			p.Styles.push_back({ style, {}, {} });

		for (const auto& t : set.at("titles"))
		{
			const std::string tid = t.at("title").get<std::string>();
			const std::string name = t.at("name").get<std::string>();
			const uint64_t id = std::stoull(tid, nullptr, 16);

			DisplayLoading({ "Checking " + name, tid });
			auto got = ClearpaneRecord::Lower(hactool::BuildIDToString(hactool::GetTitleBuildID(id)));
			auto want = ClearpaneRecord::Lower(t.at("build_id").get<std::string>());
			if (want.size() < got.size())
				want.append(got.size() - want.size(), '0');
			if (got != want)
				throw Clearpane::MismatchError(name + " isn't the version this full set was made for.");

			std::vector<std::string> paths;
			for (const auto& f : t.at("files"))
				paths.push_back(f.at("path").get<std::string>());
			auto originals = hactool::ExtractFiles(id, paths);

			for (const auto& f : t.at("files"))
			{
				const std::string path = f.at("path").get<std::string>();
				if (tid == QlaunchTid && path == "/lyt/Entrance.szs" && !base.LockOk)
				{
					p.Notes.push_back(LockSkippedNote);
					continue;
				}
				auto& orig = originals.at(path);
				if (orig.size() != f.at("size").get<uint64_t>() ||
					Clearpane::Sha256Hex(orig) != ClearpaneRecord::Lower(f.at("sha256").get<std::string>()))
					throw Clearpane::MismatchError(name + " " + path + " isn't the original this full set was made for.");

				const std::string file = path.substr(path.find_last_of('/') + 1);
				DisplayLoading({ "Building " + name, file });
				const auto sarc = Yaz0::Decompress(orig);
				std::vector<uint8_t>().swap(orig);
				for (auto& s : p.Styles)
				{
					DisplayLoading({ "Building " + name + " (" + s.Style + ")", file });
					const auto& d = f.at(s.Style);
					const auto result = ApplyDelta(sarc, fs::OpenFile(std::string(ASSET("clearpane/")) + d.at("delta").get<std::string>()));
					if (result.size() != d.at("result_size").get<uint64_t>() ||
						Clearpane::Sha256Hex(result) != ClearpaneRecord::Lower(d.at("result_sha256").get<std::string>()))
						throw std::runtime_error(name + " " + path + ": the patched file doesn't match. Nothing was written.");
					s.Files.push_back({ fs::path::RomfsFolder(tid) + path.substr(1),
						ClearpaneYaz0::Compress(result, d.at("align").get<int>()) });
				}
			}

			if (t.contains("fade"))
			{
				const auto& fade = t.at("fade");
				p.Files.push_back({ std::string(SD_PREFIX "/") + fade.at("dest").get<std::string>(),
					fs::OpenFile(std::string(ASSET("clearpane/")) + fade.at("file").get<std::string>()) });
			}
		}

		const auto& font = set.at("font");
		AddCommonFiles(p, font.at("file").get<std::string>(), font.at("sha256").get<std::string>(), base);
		FinishStyles(p);
		return p;
	}

	Clearpane::Prepared PrepareParts()
	{
		Clearpane::Prepared p;
		p.Type = Kind::Parts;
		p.Id = Clearpane::Running();
		if (!p.Id.Test && hos::Version.major < MinMajor)
			throw std::runtime_error("Clearpane needs firmware 20.0.0 or later. Nothing was written.");
		if (!ClearpaneParts::Available())
			throw std::runtime_error("This build of Clearpane has no theme parts. Nothing was written.");
		const Base base = StartInstall(p.Id);

		// A style none of whose parts could be built isn't in here
		auto built = ClearpaneParts::Build(base.LockOk);
		for (auto& [style, files] : built.Styles)
		{
			Clearpane::StyleSet s;
			s.Style = style;
			for (auto& f : files)
				s.Files.push_back({ f.Path, std::move(f.Data) });
			p.Styles.push_back(std::move(s));
		}
		p.Themed = built.Themed;
		p.Problems = built.Problems;
		if (built.LockSkipped)
			p.Notes.push_back(LockSkippedNote);

		std::string fontFile, fontSha;
		ClearpaneParts::Font(fontFile, fontSha);
		AddCommonFiles(p, fontFile, fontSha, base);
		FinishStyles(p);
		return p;
	}

	std::string Join(const std::vector<std::string>& items, const std::string& sep)
	{
		std::string s;
		for (const auto& i : items)
			s += (s.empty() ? "" : sep) + i;
		return s;
	}

	// Up to four items, then how many more
	std::string Some(const std::vector<std::string>& items)
	{
		std::string s;
		for (size_t i = 0; i < items.size() && i < 4; i++)
			s += "\n" + items[i];
		if (items.size() > 4)
			s += "\n(and " + std::to_string(items.size() - 4) + " more)";
		return s;
	}
}

#ifndef __SWITCH__
std::string Clearpane::TestSystemStyle = "dark";
#endif
#ifdef CLEARPANE_TESTS
void (*Clearpane::TestStep)(const char* what, const std::string& path) = nullptr;
#endif

std::string Clearpane::Sha256Hex(const std::vector<uint8_t>& data)
{
	uint8_t out[32] = { 0 };
#ifdef __SWITCH__
	sha256CalculateHash(out, data.data(), data.size());
#else
	mbedtls_sha256(data.data(), data.size(), out, 0);
#endif
	return Hex(out, sizeof(out));
}

std::string Clearpane::RealFirmware()
{
	return std::to_string(hos::Version.major) + "." + std::to_string(hos::Version.minor) + "." +
		std::to_string(hos::Version.micro);
}

Clearpane::Identity Clearpane::Running()
{
	Identity id;
	if (fs::Exists(GuardSwitchPath))
	{
		id.Firmware = TestFirmware;
		id.Hash = TestHash;
		id.Test = true;
	}
	else
	{
		id.Firmware = RealFirmware();
		id.Hash = RealHash();
	}
	return id;
}

std::string Clearpane::SystemStyle()
{
#ifdef __SWITCH__
	ColorSetId id = ColorSetId_Dark;
	if (R_FAILED(setsysInitialize()))
		return "";
	const Result rc = setsysGetColorSetId(&id);
	setsysExit();
	if (R_FAILED(rc))
		return "";
	return id == ColorSetId_Light ? "light" : id == ColorSetId_Dark ? "dark" : "";
#else
	return TestSystemStyle;
#endif
}

std::string Clearpane::SettingName(const std::string& style)
{
	return style == "light" ? "Basic Light" : "Basic Dark";
}

bool Clearpane::HasPatchSet()
{
	return fs::Exists(SetPath(Running().Firmware));
}

Kind Clearpane::Offer(std::string& reason)
{
	const Identity id = Running();
	if (!id.Test && hos::Version.major < MinMajor)
	{
		reason = "Clearpane needs firmware 20.0.0 or later. This console runs " + id.Firmware + ".";
		return Kind::None;
	}
	if (HasPatchSet())
		return Kind::Full;
	if (ClearpaneParts::Available())
		return Kind::Parts;
	reason = "This build of Clearpane has nothing it can install on firmware " + id.Firmware + ".";
	return Kind::None;
}

Clearpane::Status Clearpane::ReadStatus()
{
	Status s;
	s.Running = Running();
	s.SystemStyle = SystemStyle();
	RecoverRecord();
	if (fs::Exists(RecordPath))
	{
		s.Installed = true;
		try
		{
			const auto rec = LoadRecord();
			for (const auto& e : rec.Entries)
				s.Installs.push_back({ e.Firmware, e.Hash, e.Kind, e.Complete, ClearpaneRecord::FileCount(e) });
		}
		catch (const std::exception& ex)
		{
			s.RecordError = ex.what();
		}
	}

	try
	{
		const std::string nsp = ModuleDir() + "exefs.nsp";
		if (fs::Exists(nsp))
			s.Guard = GuardVersion(fs::OpenFile(nsp)) == 0 ? GuardModule::Other
				: fs::Exists(ModuleDir() + "flags/boot2.flag") ? GuardModule::On : GuardModule::Off;
	}
	catch (const std::exception&)
	{
	}

	if (fs::Exists(GuardListPath))
	{
		const auto l = ReadGuardList(GuardListPath);
		s.ListActive = true;
		s.ListDamaged = !l.Ok;
		s.ListFirmware = l.Firmware;
		s.ListMatches = ListIsFor(l, s.Running);
		s.ListStyle = l.Style;
	}
	for (const auto& set : StoredSets())
	{
		if (!set.Usable())
			continue; // what a power cut left of a set, or a damaged list's files: nothing brings those back
		const bool running = ListIsFor(set.List, s.Running);
		auto& names = running ? s.StoredStyles : s.Stored;
		const std::string& name = running ? set.List.Style : set.List.Firmware;
		if (std::find(names.begin(), names.end(), name) == names.end())
			names.push_back(name);
	}
	s.TestSwitch = fs::Exists(GuardSwitchPath);
	for (const auto& l : ReadLines(GuardLogPath))
		if (StartsWith(l, "result: "))
			s.LastBoot = l.substr(8);
	// The lock screen needs NXThemes Installer's HOME Menu patch on firmware 9.0.0 and later. Clearpane, like NXThemes
	// Installer, fetches it when it starts; right after a restart, or offline, that can fail (stage 5's check 11)
	if (hos::Version.major >= 9 && !PatchMng::QlaunchBuildId().empty())
		s.LockPatchMissing = !fs::Exists(fs::path::CfwFolder() + "exefs_patches/NxThemesInstaller/" + PatchMng::QlaunchBuildId() + ".ips");
	return s;
}

Clearpane::Prepared Clearpane::Prepare(Kind kind)
{
	if (kind == Kind::Full)
		return PrepareFull();
	if (kind == Kind::Parts)
		return PrepareParts();
	throw std::runtime_error("Nothing to install.");
}

std::string Clearpane::Write(Prepared& p)
{
	DisplayLoading("Writing...");
	auto rec = LoadRecordForWriting();
	KeepReplacedModule();
	PutAsideOtherList(p.Id);

	// Files in place that this install doesn't put there: the ones this version doesn't use any more (after a rename, say),
	// and archives only the other style has (a part can fit in one style only), which the active list wouldn't cover.
	// They're deleted while they're still what Clearpane wrote.
	const auto earlier = rec;
	std::unordered_set<std::string> unused, active;
	for (const auto& f : ClearpaneRecord::Replace(rec, MakeEntry(p, false)))
		unused.insert(f.Path);
	for (const auto& s : p.Styles)
		if (s.Style == p.Active)
			for (const auto& f : s.Files)
				active.insert(f.Path);
	size_t cleaned = 0;
	for (const auto& path : ClearpaneRecord::Paths(earlier))
	{
		std::error_code ec;
		if (!unused.count(path) && (!ClearpaneRecord::IsStyleFile(path) || active.count(path)))
			continue;
		if (!std::filesystem::is_regular_file(path, ec) || !ClearpaneRecord::IsOurs(earlier, path, Sha256Hex(fs::OpenFile(path))))
			continue;
		DeleteItem(path);
		RemoveEmptyParents(path);
		cleaned += unused.count(path);
	}
	SaveRecord(rec);

	const size_t total = p.FileCount();
	size_t written = 0;
	const auto write = [&](const std::string& path, const std::vector<uint8_t>& data) {
		DisplayLoading({ "Writing " + std::to_string(++written) + " of " + std::to_string(total),
			path.substr(path.find_last_of('/') + 1) });
		WriteFileChecked(path, data);
	};

	const std::string module = ModuleDir();
	for (const auto& o : p.Files)
		if (StartsWith(o.Path, module))
			write(o.Path, o.Data);

	const std::string hash = ClearpaneRecord::Lower(p.Id.Hash);
	for (const auto& set : StoredSets())
	{
		const std::string folder = ClearpaneRecord::Lower(set.Folder);
		if (folder == hash || folder == hash + "-dark" || folder == hash + "-light" || folder == DamagedSet)
			DeleteSet(set.Dir);
	}

	const auto setDir = [&](const std::string& style) { return GuardSetsDir + p.Id.Hash + "-" + style; };
	for (const auto& s : p.Styles)
	{
		if (s.Style != p.Active || HasBytes(GuardListPath, std::vector<uint8_t>(s.List.begin(), s.List.end())))
			continue;
		// By way of its stored set, where the next boot finds it if this is cut off just after the old list went
		const std::string list = setDir(s.Style) + "/guard.txt";
		WriteFileChecked(list, s.List);
		MoveItem(list, GuardListPath);
		RemoveEmptyParents(list);
	}
	for (const auto& o : p.Files)
		if (!StartsWith(o.Path, module))
			write(o.Path, o.Data);
	for (const auto& s : p.Styles)
		if (s.Style == p.Active)
			for (const auto& o : s.Files)
				write(o.Path, o.Data);

	for (const auto& s : p.Styles)
	{
		if (s.Style == p.Active)
			continue;
		for (const auto& o : s.Files)
			write(setDir(s.Style) + SdPath(o.Path), o.Data);
		WriteFileChecked(setDir(s.Style) + "/guard.txt", s.List);
	}

	ClearpaneRecord::Replace(rec, MakeEntry(p, true));
	SaveRecord(rec);

	const std::string files = std::to_string(total) + " files";
	const std::string styles = p.Styles.size() > 1 ? "in both styles, dark and light" : "in the " + p.Active + " style";
	std::string msg;
	if (p.Type == Kind::Full)
		msg = "Clearpane is installed for firmware " + p.Id.Firmware + " " + styles + " (" + files + "), with its boot guard: "
			"after a firmware update the console starts with the stock look until you install again.";
	else
		msg = "Clearpane's parts are installed for firmware " + p.Id.Firmware + " " + styles + " (" + files + "): " +
			Join(p.Themed, ", ") + ", and the system font. The boot guard switches them off after a firmware update.";
	if (p.Styles.size() > 1)
		msg += " System Settings > Themes picks the style, Basic Dark or Basic Light: restart after changing it.";
	if (cleaned)
		msg += " " + std::to_string(cleaned) + (cleaned == 1 ? " file" : " files") +
			" of the earlier install that this version doesn't use " + (cleaned == 1 ? "was" : "were") + " deleted.";
	msg += " Restart the console before opening other screens.";
	for (const auto& n : p.Notes)
		msg += "\n\n" + n;
	return msg;
}

std::vector<std::string> Clearpane::ChangedFiles()
{
	std::vector<std::string> changed;
	if (!fs::Exists(RecordPath))
		return changed;
	const auto rec = LoadRecord();
	DisplayLoading("Checking the installed files...");
	const std::string moduleDir = ModuleDir();
	const bool otherModule = OtherModule();
	for (const auto& p : ClearpaneRecord::Paths(rec))
	{
		// Another boot module is left alone anyway
		if (StartsWith(p, moduleDir) && otherModule)
			continue;
		std::error_code ec;
		if (std::filesystem::is_regular_file(p, ec) && !ClearpaneRecord::IsOurs(rec, p, Sha256Hex(fs::OpenFile(p))))
			changed.push_back(SdPath(p));
	}
	return changed;
}

std::string Clearpane::Remove(bool deleteChanged)
{
	if (!fs::Exists(RecordPath))
		throw std::runtime_error("There's no record of a Clearpane install on this SD card, so there's nothing to remove.");
	const auto rec = LoadRecord();

	const std::string moduleDir = ModuleDir();
	const std::string home = fs::path::FsMitmFolder() + QlaunchTid + "/";
	const std::string versionFile = home + "version_hash.bin";
	const bool otherModule = OtherModule();
	DisplayLoading("Removing Clearpane...");

	// What the boot guard keeps aside goes first: if this is cut off, it has nothing left to swap in
	size_t removed = 0, stored = 0, missing = 0;
	std::unordered_set<std::string> wasStored;
	for (const auto& set : StoredSets())
	{
		std::vector<std::string> files;
		ListTree(set.Dir, files);
		for (const auto& f : files)
		{
			if (f == set.Dir + "/guard.txt")
				continue;
			stored++;
			wasStored.insert(f.substr(set.Dir.size()));
		}
		DeleteSet(set.Dir);
	}

	// Then the recorded files: the ones that can crash an app on another firmware before the rest, and the boot guard,
	// which moves them out of the way until then, last
	auto paths = ClearpaneRecord::Paths(rec);
	const auto turn = [&](const std::string& p) {
		return p == versionFile ? 1 : ClearpaneRecord::IsStyleFile(p) ? 0 : StartsWith(p, moduleDir) ? 3 : 2;
	};
	std::stable_sort(paths.begin(), paths.end(), [&](const std::string& a, const std::string& b) { return turn(a) < turn(b); });
	std::vector<std::string> kept;
	bool homeKept = false;
	for (const auto& p : paths)
	{
		std::error_code ec;
		std::filesystem::remove(p + ".cptmp", ec); // from an install that was cut off
		if (StartsWith(p, moduleDir) && otherModule)
			continue; // leave it
		if (std::filesystem::exists(p, ec))
		{
			// NXThemes Installer's module deletes a HOME Menu folder that has no version_hash.bin, so that stays with any
			// other file kept there
			if ((p == versionFile && homeKept) || (!deleteChanged && !ClearpaneRecord::IsOurs(rec, p, Sha256Hex(fs::OpenFile(p)))))
			{
				kept.push_back(SdPath(p));
				homeKept |= StartsWith(p, home);
				continue;
			}
			DeleteItem(p);
			removed++;
		}
		else if (!wasStored.count(SdPath(p)))
			missing++;
		std::filesystem::remove(p + ".cpoff", ec); // a file the guard couldn't store, renamed in place
	}
	for (const auto& p : paths)
		RemoveEmptyParents(p);

	// The boot module Install replaced comes back, its program last: it being there means all of it is
	bool putBack = false;
	if (!fs::Exists(moduleDir + "exefs.nsp") && fs::Exists(ReplacedDir + "exefs.nsp"))
	{
		if (fs::Exists(ReplacedDir + "toolbox.json"))
			WriteFileChecked(moduleDir + "toolbox.json", fs::OpenFile(ReplacedDir + "toolbox.json"));
		if (fs::Exists(ReplacedDir + "boot2.flag"))
			WriteFileChecked(moduleDir + "flags/boot2.flag", fs::OpenFile(ReplacedDir + "boot2.flag"));
		WriteFileChecked(moduleDir + "exefs.nsp", fs::OpenFile(ReplacedDir + "exefs.nsp"));
		putBack = true;
	}

	// The guard's list, its log and test switch and the kept module; the record last, so that Remove can be run again if
	// anything before it was cut off
	const std::string config = SD_PREFIX "/config/clearpane";
	std::vector<std::string> files, folders;
	ListFolder(config, files, folders);
	for (const auto& f : folders)
		DeleteTree(f);
	for (const auto& f : files)
		if (f != RecordPath)
			DeleteItem(f);
	DeleteItem(RecordPath);
	DeleteItem(config);

	std::string msg = "Clearpane is removed (" + std::to_string(removed) + " files";
	if (stored)
		msg += ", and " + std::to_string(stored) + " the boot guard kept aside";
	if (missing)
		msg += "; " + std::to_string(missing) + (missing == 1 ? " was" : " were") + " already gone";
	msg += ").";
	if (putBack)
		msg += " NXThemes Installer's own boot module is back.";
	msg += " Restart the console before opening other screens.";
	if (!kept.empty())
		msg += "\n\nThese files were kept, and nothing records them now:" + Some(kept);
	return msg;
}
