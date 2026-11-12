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
#include "ClearpaneInstall.hpp"
#include "ClearpaneParts.hpp"
#include "ClearpaneRecord.hpp"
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

	// The "hash" and "firmware" lines of a guard list
	void ListStamp(const std::string& path, std::string& hash, std::string& firmware)
	{
		hash.clear();
		firmware.clear();
		for (const auto& l : ReadLines(path))
		{
			if (StartsWith(l, "hash "))
				hash = l.substr(5);
			else if (StartsWith(l, "firmware "))
				firmware = l.substr(9);
		}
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

	bool HasMarker(const std::vector<uint8_t>& data, const std::string& marker)
	{
		return std::search(data.begin(), data.end(), marker.begin(), marker.end()) != data.end();
	}

	// Whether the boot module in place is Clearpane's guard
	bool ModuleIsOurs()
	{
		const std::string nsp = ModuleDir() + "exefs.nsp";
		return fs::Exists(nsp) && HasMarker(fs::OpenFile(nsp), GuardMarker);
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

	// Write to a temporary name, check every byte went out, then replace the file
	void WriteFileChecked(const std::string& path, const std::vector<uint8_t>& data)
	{
		std::filesystem::create_directories(std::filesystem::path(path).parent_path());
		const std::string tmp = path + ".cptmp";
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
			remove(path.c_str());
		if (rename(tmp.c_str(), path.c_str()) != 0)
			throw std::runtime_error("Can't rename " + tmp + " to " + path);
	}

	// The boot guard's list: the firmware's version hash, then every file that can crash an app on another firmware
	// (the format is in ThemeSysmodule/source/guard.h)
	std::string GuardList(const std::string& hash, const std::string& firmware, const std::vector<Clearpane::OutFile>& outs)
	{
		std::string s = "clearpane-guard 1\nhash " + hash + "\nfirmware " + firmware + "\n";
		for (const auto& o : outs)
		{
			if (!o.Guard)
				continue;
			const std::string p = SdPath(o.Path);
			if (!StartsWith(p, "/atmosphere/contents/"))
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
		if (HasMarker(nsp, GuardMarker))
			return;
		if (fs::DirectoryExists(ReplacedDir))
			fs::DeleteDirectory(RecordDir + "replaced-module");
		WriteFileChecked(ReplacedDir + "exefs.nsp", nsp);
		if (fs::Exists(dir + "toolbox.json"))
			WriteFileChecked(ReplacedDir + "toolbox.json", fs::OpenFile(dir + "toolbox.json"));
		if (fs::Exists(dir + "flags/boot2.flag"))
			WriteFileChecked(ReplacedDir + "boot2.flag", fs::OpenFile(dir + "flags/boot2.flag"));
	}

	// Removes a file's parent folders while they're empty, up to (not including) the folders every SD card has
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
			if (!std::filesystem::is_directory(dir, ec) || !std::filesystem::is_empty(dir, ec))
				break;
			std::filesystem::remove(dir, ec);
			if (ec)
				break;
			dir = dir.parent_path();
		}
	}

	// The folders of the sets the boot guard stored
	std::vector<std::string> StoredSetDirs()
	{
		std::vector<std::string> dirs;
		std::error_code ec;
		if (!std::filesystem::is_directory(GuardSetsDir, ec))
			return dirs;
		for (const auto& e : std::filesystem::directory_iterator(GuardSetsDir, ec))
			if (e.is_directory(ec))
				dirs.push_back(e.path().string());
		return dirs;
	}

	// The version hash a format 1 or 2 record's install had: the one on the guard list made for its firmware, active
	// or stored
	std::string HashForFirmware(const std::string& firmware)
	{
		std::string hash, fw;
		ListStamp(GuardListPath, hash, fw);
		if (!hash.empty() && fw == firmware)
			return hash;
		for (const auto& dir : StoredSetDirs())
		{
			ListStamp(dir + "/guard.txt", hash, fw);
			if (!hash.empty() && fw == firmware)
				return hash;
		}
		return "";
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
		const std::string text = ClearpaneRecord::Serialize(r);
		WriteFileChecked(RecordPath, std::vector<uint8_t>(text.begin(), text.end()));
	}

	ClearpaneRecord::Entry MakeEntry(const Clearpane::Prepared& p, bool complete)
	{
		ClearpaneRecord::Entry e;
		e.Firmware = p.Id.Firmware;
		e.Hash = ClearpaneRecord::Lower(p.Id.Hash);
		e.Kind = p.Type == Kind::Parts ? "parts" : "full";
		e.Complete = complete;
		e.AppVersion = Version::Number;
		for (const auto& f : p.Files)
			e.Files.push_back({ f.Path, f.Data.size(), complete ? Clearpane::Sha256Hex(f.Data) : std::string() });
		return e;
	}

	// The checks every install starts with: the boot guard can be installed for this firmware, the record can be read
	std::vector<uint8_t> GuardModuleForInstall(const Clearpane::Identity& id)
	{
		if (!HashUsable(id.Hash))
			throw std::runtime_error("The boot guard can't use this firmware's version hash. Nothing was written.");
		auto module = fs::OpenFile(ASSET("sysmodule/ThemeSysmodule.nsp"));
		if (!HasMarker(module, GuardMarker))
			throw std::runtime_error("This build of Clearpane has no boot guard. Nothing was written.");
		LoadRecordForWriting();
		return module;
	}

	struct LockPatch
	{
		std::string Path;
		bool Existed = false;
		bool Ok = false;
	};

	// The lock screen needs NXThemes Installer's HOME Menu patch on firmware 9.0.0 and later (stock behaviour; the
	// installer also writes it at every start when it has one for this HOME Menu)
	LockPatch EnsureLockPatch()
	{
		LockPatch l;
		l.Path = fs::path::CfwFolder() + "exefs_patches/NxThemesInstaller/" + PatchMng::QlaunchBuildId() + ".ips";
		l.Existed = fs::Exists(l.Path);
		l.Ok = PatchMng::EnsureInstalled() == PatchMng::InstallResult::Ok;
		return l;
	}

	const char* LockSkippedNote =
		"The lock screen was left as it is: its HOME Menu patch for this firmware isn't installed. The \"Themes patches\" "
		"page can download it; then install again.";

	// The files every install writes besides the theme's archives: the font (as NXThemes Installer installs a .ttf),
	// the small files it writes next to a theme, its lock-screen patch if written just now, and the boot guard
	void AddCommonFiles(Clearpane::Prepared& p, const std::string& fontFile, const std::string& fontSha,
		const LockPatch& lock, const std::vector<uint8_t>& module)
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
		// On the guard's list too: it moves with the HOME Menu's files, so NXThemes Installer's own check (which the
		// guard keeps) always sees a consistent folder
		p.Files.push_back({ fs::path::FsMitmFolder() + QlaunchTid + "/version_hash.bin", VersionHashFile(p.Id), true });
		if (!lock.Existed && lock.Ok && fs::Exists(lock.Path))
			p.Files.push_back({ lock.Path, fs::OpenFile(lock.Path) });

		// The boot guard, in the place of NXThemes Installer's update-detection module
		p.Files.push_back({ ModuleDir() + "exefs.nsp", module });
		p.Files.push_back({ ModuleDir() + "toolbox.json", fs::OpenFile(ASSET("sysmodule/toolbox.json")) });
		p.Files.push_back({ ModuleDir() + "flags/boot2.flag", { 'a' } });
		p.List = GuardList(p.Id.Hash, p.Id.Firmware, p.Files);
	}

	Clearpane::Prepared PrepareFull()
	{
		Clearpane::Prepared p;
		p.Type = Kind::Full;
		p.Id = Clearpane::Running();
		if (!Clearpane::HasPatchSet())
			throw std::runtime_error("This version of Clearpane has no full set for firmware " + p.Id.Firmware + ".");
		const json set = LoadJson(SetPath(p.Id.Firmware));
		if (set.value("format", 0) != 2)
			throw std::runtime_error("The patch set for " + p.Id.Firmware + " has an unknown format.");
		const auto module = GuardModuleForInstall(p.Id);
		const LockPatch lock = EnsureLockPatch();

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
				if (tid == QlaunchTid && path == "/lyt/Entrance.szs" && !lock.Ok)
				{
					p.Notes.push_back(LockSkippedNote);
					continue;
				}
				auto& orig = originals.at(path);
				if (orig.size() != f.at("size").get<uint64_t>() ||
					Clearpane::Sha256Hex(orig) != ClearpaneRecord::Lower(f.at("sha256").get<std::string>()))
					throw Clearpane::MismatchError(name + " " + path + " isn't the original this full set was made for.");

				DisplayLoading({ "Building " + name, path.substr(path.find_last_of('/') + 1) });
				const auto sarc = Yaz0::Decompress(orig);
				std::vector<uint8_t>().swap(orig);
				const auto result = ApplyDelta(sarc, fs::OpenFile(std::string(ASSET("clearpane/")) + f.at("delta").get<std::string>()));
				if (result.size() != f.at("result_size").get<uint64_t>() ||
					Clearpane::Sha256Hex(result) != ClearpaneRecord::Lower(f.at("result_sha256").get<std::string>()))
					throw std::runtime_error(name + " " + path + ": the patched file doesn't match. Nothing was written.");

				p.Files.push_back({ fs::path::RomfsFolder(tid) + path.substr(1), Yaz0::Compress(result, 3, f.at("align").get<int>()), true });
			}

			if (t.contains("fade"))
			{
				const auto& fade = t.at("fade");
				p.Files.push_back({ std::string(SD_PREFIX "/") + fade.at("dest").get<std::string>(),
					fs::OpenFile(std::string(ASSET("clearpane/")) + fade.at("file").get<std::string>()) });
			}
		}

		const auto& font = set.at("font");
		AddCommonFiles(p, font.at("file").get<std::string>(), font.at("sha256").get<std::string>(), lock, module);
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
		const auto module = GuardModuleForInstall(p.Id);
		const LockPatch lock = EnsureLockPatch();

		auto built = ClearpaneParts::Build(lock.Ok);
		for (auto& f : built.Files)
			p.Files.push_back({ f.Path, std::move(f.Data), true });
		p.Themed = built.Themed;
		p.Problems = built.Problems;
		if (built.LockSkipped)
			p.Notes.push_back(LockSkippedNote);

		std::string fontFile, fontSha;
		ClearpaneParts::Font(fontFile, fontSha);
		AddCommonFiles(p, fontFile, fontSha, lock, module);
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
	if (fs::Exists(RecordPath))
	{
		s.Installed = true;
		try
		{
			const auto rec = LoadRecord();
			for (const auto& e : rec.Entries)
				s.Installs.push_back({ e.Firmware, e.Hash, e.Kind, e.Complete, e.Files.size() });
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
			s.Guard = !HasMarker(fs::OpenFile(nsp), GuardMarker) ? GuardModule::Other
				: fs::Exists(ModuleDir() + "flags/boot2.flag") ? GuardModule::On : GuardModule::Off;
	}
	catch (const std::exception&)
	{
	}

	if (fs::Exists(GuardListPath))
	{
		std::string hash;
		s.ListActive = true;
		ListStamp(GuardListPath, hash, s.ListFirmware);
		s.ListMatches = ClearpaneRecord::Lower(hash) == ClearpaneRecord::Lower(s.Running.Hash);
	}
	for (const auto& dir : StoredSetDirs())
	{
		std::string hash, firmware;
		ListStamp(dir + "/guard.txt", hash, firmware);
		const std::string folder = std::filesystem::path(dir).filename().string();
		if (ClearpaneRecord::Lower(folder) == ClearpaneRecord::Lower(s.Running.Hash))
			s.StoredForRunning = true;
		else
			s.Stored.push_back(firmware.empty() ? folder : firmware);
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
	// A set the guard stored for this firmware is older than what's about to be written
	if (fs::DirectoryExists(GuardSetsDir + p.Id.Hash))
		fs::DeleteDirectory(GuardSetsDir + p.Id.Hash);

	// Files the earlier install for this firmware wrote and this one doesn't (after a rename, say): deleted while
	// they're still the ones Clearpane wrote
	size_t cleaned = 0;
	for (const auto& f : ClearpaneRecord::Replace(rec, MakeEntry(p, false)))
	{
		std::error_code ec;
		if (f.Sha256.empty() || !std::filesystem::is_regular_file(f.Path, ec) || Sha256Hex(fs::OpenFile(f.Path)) != f.Sha256)
			continue;
		std::filesystem::remove(f.Path, ec);
		if (!ec)
		{
			cleaned++;
			RemoveEmptyParents(f.Path);
		}
	}
	SaveRecord(rec);

	size_t written = 0;
	for (const auto& o : p.Files)
	{
		DisplayLoading({ "Writing " + std::to_string(++written) + " of " + std::to_string(p.Files.size()),
			o.Path.substr(o.Path.find_last_of('/') + 1) });
		WriteFileChecked(o.Path, o.Data);
	}
	// The guard's list goes last: a boot after an install that was cut off never finds a list without its files
	WriteFileChecked(GuardListPath, std::vector<uint8_t>(p.List.begin(), p.List.end()));
	ClearpaneRecord::Replace(rec, MakeEntry(p, true));
	SaveRecord(rec);

	std::string msg;
	if (p.Type == Kind::Full)
		msg = "Clearpane is installed for firmware " + p.Id.Firmware + " (" + std::to_string(p.Files.size()) +
			" files), with its boot guard: after a firmware update the console starts with the stock look until you "
			"install again.";
	else
		msg = "Clearpane's parts are installed for firmware " + p.Id.Firmware + " (" + std::to_string(p.Files.size()) +
			" files): " + Join(p.Themed, ", ") + ", and the system font. The boot guard switches them off after a "
			"firmware update.";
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
	const bool moduleOurs = ModuleIsOurs();
	for (const auto& p : ClearpaneRecord::Paths(rec))
	{
		// Another boot module is left alone anyway
		if (StartsWith(p, moduleDir) && !moduleOurs)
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
	const bool moduleOurs = ModuleIsOurs();
	const auto sets = StoredSetDirs();
	const auto paths = ClearpaneRecord::Paths(rec);
	size_t removed = 0, stored = 0, missing = 0;
	std::vector<std::string> kept;

	DisplayLoading("Removing Clearpane...");
	for (const auto& p : paths)
	{
		std::error_code ec;
		if (StartsWith(p, moduleDir) && !moduleOurs)
			continue; // another boot module was put in our place: leave it
		if (std::filesystem::exists(p, ec))
		{
			if (!deleteChanged && !ClearpaneRecord::IsOurs(rec, p, Sha256Hex(fs::OpenFile(p))))
			{
				kept.push_back(SdPath(p));
				continue;
			}
			std::filesystem::remove(p, ec);
			if (ec)
				throw std::runtime_error("Can't delete " + p);
			removed++;
		}
		else if (std::any_of(sets.begin(), sets.end(), [&](const std::string& s) { return fs::Exists(s + SdPath(p)); }))
			stored++;
		else
			missing++;
		std::filesystem::remove(p + ".cptmp", ec);
		std::filesystem::remove(p + ".cpoff", ec); // a file the guard couldn't store, renamed in place
	}
	for (const auto& p : paths)
		RemoveEmptyParents(p);

	// The boot module Install replaced comes back
	bool putBack = false;
	if (!fs::Exists(moduleDir + "exefs.nsp") && fs::Exists(ReplacedDir + "exefs.nsp"))
	{
		WriteFileChecked(moduleDir + "exefs.nsp", fs::OpenFile(ReplacedDir + "exefs.nsp"));
		if (fs::Exists(ReplacedDir + "toolbox.json"))
			WriteFileChecked(moduleDir + "toolbox.json", fs::OpenFile(ReplacedDir + "toolbox.json"));
		if (fs::Exists(ReplacedDir + "boot2.flag"))
			WriteFileChecked(moduleDir + "flags/boot2.flag", fs::OpenFile(ReplacedDir + "boot2.flag"));
		putBack = true;
	}

	// The guard's list, its stored sets, its log and test switch, the kept module, and the record
	fs::DeleteDirectory(SD_PREFIX "/config/clearpane");

	std::string msg = "Clearpane is removed (" + std::to_string(removed) + " files";
	if (stored)
		msg += ", " + std::to_string(stored) + " the boot guard had stored for another firmware";
	if (missing)
		msg += ", " + std::to_string(missing) + " were already gone";
	msg += ").";
	if (putBack)
		msg += " NXThemes Installer's own boot module is back.";
	msg += " Restart the console before opening other screens.";
	if (!kept.empty())
		msg += "\n\nThese changed files were kept, and nothing records them now:" + Some(kept);
	return msg;
}
