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
#include "ClearpaneInstall.hpp"
#include "hactool.hpp"
#include "PatchMng.hpp"
#include "../Dialogs.hpp"
#include "../fs.hpp"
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

namespace
{
	const std::string RecordDir = SD_PREFIX "/config/clearpane/";
	const std::string RecordPath = RecordDir + "installed.json";
	const std::string QlaunchTid = "0100000000001000";

	struct OutFile
	{
		std::string Path;
		std::vector<uint8_t> Data;
	};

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

	std::string Sha256Hex(const std::vector<uint8_t>& data)
	{
		uint8_t out[32] = { 0 };
#ifdef __SWITCH__
		sha256CalculateHash(out, data.data(), data.size());
#else
		mbedtls_sha256(data.data(), data.size(), out, 0);
#endif
		return Hex(out, sizeof(out));
	}

	std::string Lower(std::string s)
	{
		for (auto& c : s)
			c = (char)((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
		return s;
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

	void WriteRecord(const std::string& firmware, bool complete, const std::vector<OutFile>& files)
	{
		json rec;
		rec["format"] = 1;
		rec["app"] = "Clearpane";
		rec["firmware"] = firmware;
		rec["complete"] = complete;
		json list = json::array();
		for (const auto& f : files)
		{
			json e;
			e["path"] = f.Path;
			e["size"] = f.Data.size();
			e["sha256"] = complete ? Sha256Hex(f.Data) : std::string();
			list.push_back(e);
		}
		rec["files"] = list;
		const std::string text = rec.dump(1);
		WriteFileChecked(RecordPath, std::vector<uint8_t>(text.begin(), text.end()));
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
}

std::string Clearpane::RunningFirmware()
{
	return std::to_string(hos::Version.major) + "." + std::to_string(hos::Version.minor) + "." +
		std::to_string(hos::Version.micro);
}

bool Clearpane::HasPatchSet()
{
	return fs::Exists(SetPath(RunningFirmware()));
}

Clearpane::Status Clearpane::ReadStatus()
{
	Status s;
	try
	{
		if (!fs::Exists(RecordPath))
			return s;
		const json rec = LoadJson(RecordPath);
		s.Installed = true;
		s.Complete = rec.value("complete", false);
		s.Firmware = rec.value("firmware", std::string());
		s.Files = rec.contains("files") ? rec["files"].size() : 0;
	}
	catch (const std::exception&)
	{
		s.Installed = true;
	}
	return s;
}

std::string Clearpane::Install()
{
	const std::string firmware = RunningFirmware();
	if (!HasPatchSet())
		throw std::runtime_error("This version of Clearpane has no patch set for firmware " + firmware + ".");
	const json set = LoadJson(SetPath(firmware));
	if (set.value("format", 0) != 2)
		throw std::runtime_error("The patch set for " + firmware + " has an unknown format.");

	// The lock screen needs the installer's HOME Menu patch on firmware 9.0.0 and later (stock behaviour)
	const std::string ipsPath = fs::path::CfwFolder() + "exefs_patches/NxThemesInstaller/" + PatchMng::QlaunchBuildId() + ".ips";
	const bool ipsExisted = fs::Exists(ipsPath);
	const bool lockOk = PatchMng::EnsureInstalled() == PatchMng::InstallResult::Ok;

	std::vector<OutFile> outs;
	std::string skipped;

	for (const auto& t : set.at("titles"))
	{
		const std::string tid = t.at("title").get<std::string>();
		const std::string name = t.at("name").get<std::string>();
		const uint64_t id = std::stoull(tid, nullptr, 16);

		DisplayLoading({ "Checking " + name, tid });
		auto got = Lower(hactool::BuildIDToString(hactool::GetTitleBuildID(id)));
		auto want = Lower(t.at("build_id").get<std::string>());
		if (want.size() < got.size())
			want.append(got.size() - want.size(), '0');
		if (got != want)
			throw std::runtime_error(name + " isn't the version this patch set was made for. Nothing was written.");

		std::vector<std::string> paths;
		for (const auto& f : t.at("files"))
			paths.push_back(f.at("path").get<std::string>());
		auto originals = hactool::ExtractFiles(id, paths);

		for (const auto& f : t.at("files"))
		{
			const std::string path = f.at("path").get<std::string>();
			if (tid == QlaunchTid && path == "/lyt/Entrance.szs" && !lockOk)
			{
				skipped = "The lock screen was left as it is: its HOME Menu patch isn't installed (see the installer's patch page).";
				continue;
			}
			auto& orig = originals.at(path);
			if (orig.size() != f.at("size").get<uint64_t>() || Sha256Hex(orig) != Lower(f.at("sha256").get<std::string>()))
				throw std::runtime_error(name + " " + path + " isn't the original this patch set was made for. Nothing was written.");

			DisplayLoading({ "Building " + name, path.substr(path.find_last_of('/') + 1) });
			const auto sarc = Yaz0::Decompress(orig);
			std::vector<uint8_t>().swap(orig);
			const auto result = ApplyDelta(sarc, fs::OpenFile(std::string(ASSET("clearpane/")) + f.at("delta").get<std::string>()));
			if (result.size() != f.at("result_size").get<uint64_t>() || Sha256Hex(result) != Lower(f.at("result_sha256").get<std::string>()))
				throw std::runtime_error(name + " " + path + ": the patched file doesn't match. Nothing was written.");

			outs.push_back({ fs::path::RomfsFolder(tid) + path.substr(1), Yaz0::Compress(result, 3, f.at("align").get<int>()) });
		}

		if (t.contains("fade"))
		{
			const auto& fade = t.at("fade");
			outs.push_back({ std::string(SD_PREFIX "/") + fade.at("dest").get<std::string>(),
				fs::OpenFile(std::string(ASSET("clearpane/")) + fade.at("file").get<std::string>()) });
		}
	}

	// The font, as NXThemes Installer installs a .ttf, and the small files it writes next to a theme
	DisplayLoading("Preparing the font...");
	const auto& font = set.at("font");
	const auto ttf = fs::OpenFile(std::string(ASSET("clearpane/")) + font.at("file").get<std::string>());
	if (Sha256Hex(ttf) != Lower(font.at("sha256").get<std::string>()))
		throw std::runtime_error("The font in this build is damaged. Nothing was written.");
	outs.push_back({ fs::path::RomfsFolder("0100000000000811") + "nintendo_udsg-r_std_003.bfttf", SwitchThemesCommon::TTF::ConvertToBFTTF(ttf) });
	outs.push_back({ fs::path::RomfsFolder("0100000000000039") + "dummy.bin", { 0x36, 0x36, 0x36 } });
	for (const char* flagTid : { "0100000000001000", "0100000000001013", "0100000000001007", "0100000000000811", "0100000000000039" })
		outs.push_back({ fs::path::FsMitmFolder() + flagTid + "/fsmitm.flag", {} });
	outs.push_back({ fs::path::FsMitmFolder() + QlaunchTid + "/version_hash.bin",
		std::vector<uint8_t>(hos::VersionHash.begin(), hos::VersionHash.end()) });
	if (!ipsExisted && lockOk && fs::Exists(ipsPath))
		outs.push_back({ ipsPath, fs::OpenFile(ipsPath) });

	// Everything is built and checked: write
	WriteRecord(firmware, false, outs);
	size_t written = 0;
	for (const auto& o : outs)
	{
		DisplayLoading({ "Writing " + std::to_string(++written) + " of " + std::to_string(outs.size()),
			o.Path.substr(o.Path.find_last_of('/') + 1) });
		WriteFileChecked(o.Path, o.Data);
	}
	WriteRecord(firmware, true, outs);

	std::string msg = "Clearpane is installed for firmware " + firmware + " (" + std::to_string(outs.size()) +
		" files). Restart the console before opening other screens.";
	if (!skipped.empty())
		msg += "\n\n" + skipped;
	return msg;
}

std::string Clearpane::Remove()
{
	if (!fs::Exists(RecordPath))
		throw std::runtime_error("There's no record of a Clearpane install on this SD card, so there's nothing to remove.");
	const json rec = LoadJson(RecordPath);

	size_t removed = 0, missing = 0;
	std::vector<std::string> paths;
	for (const auto& f : rec.at("files"))
		paths.push_back(f.at("path").get<std::string>());

	DisplayLoading("Removing Clearpane...");
	for (const auto& p : paths)
	{
		std::error_code ec;
		if (std::filesystem::exists(p, ec))
		{
			std::filesystem::remove(p, ec);
			if (ec)
				throw std::runtime_error("Can't delete " + p);
			removed++;
		}
		else
			missing++;
		std::filesystem::remove(p + ".cptmp", ec);
	}
	for (const auto& p : paths)
		RemoveEmptyParents(p);

	fs::Delete(RecordPath);
	RemoveEmptyParents(RecordPath);

	std::string msg = "Clearpane is removed (" + std::to_string(removed) + " files";
	if (missing)
		msg += ", " + std::to_string(missing) + " were already gone";
	msg += "). Restart the console before opening other screens.";
	return msg;
}
