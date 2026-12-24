// Added for Clearpane (2026-12-23): Linux tests for Install and Remove in two styles. The app's own ClearpaneInstall.cpp
// and ClearpaneRecord.cpp work on a folder that stands in for the SD card ("F:", as in the Windows build), and the real
// boot guard (ThemeSysmodule/source/guard.c) starts the console on it. The theme, the console's programs and the font are
// made up here, so nothing of Nintendo's is committed. Every change to the card can be the last one before the power goes
// (Clearpane::TestStep): the "cut" groups try each step of Install and Remove, start the console on the same and on
// another firmware, then install again or remove, and compare the whole card with what it should be.
// Run: make -j4 -C SwitchThemesNX/test/clearpane
#include "../../source/SwitchTools/ClearpaneInstall.hpp"
#include "../../source/SwitchTools/ClearpaneParts.hpp"
#include "../../source/SwitchTools/ClearpaneRecord.hpp"
#include "../../source/SwitchTools/ClearpaneYaz0.hpp"
#include "../../source/SwitchTools/PatchMng.hpp"
#include "../../source/SwitchTools/hactool.hpp"
#include "../../source/SwitchThemesCommon/Common.hpp"
#include "../../source/SwitchThemesCommon/SarcLib/Yaz0.hpp"
#include "../../source/SwitchThemesCommon/json.hpp"
#include "../../source/Dialogs.hpp"
#include "../../source/fs.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>

extern "C"
{
#include "../../../ThemeSysmodule/source/guard.h"
	void gfs_posix_init(const char* root);
}

using Bytes = std::vector<uint8_t>;
using Files = std::map<std::string, Bytes>; // by path on the card, "/atmosphere/..."; an empty folder ends in "/"
using json = nlohmann::json;
using Clearpane::Kind;

namespace
{
	int failures = 0, checks = 0;
	std::string scene; // what's being tried, for the failure lines

	void Fail(const std::string& what)
	{
		if (++failures <= 40)
			std::printf("  FAIL [%s] %s\n", scene.c_str(), what.c_str());
		if (failures <= 3)
			std::printf("  -- the last start's log:\n%s", glog_text());
	}

#define CHECK(cond) do { checks++; if (!(cond)) Fail(std::to_string(__LINE__) + ": " #cond); } while (0)

	Bytes Text(const std::string& s)
	{
		return Bytes(s.begin(), s.end());
	}

	bool Has(const std::string& s, const std::string& part)
	{
		return s.find(part) != std::string::npos;
	}

	bool EndsWith(const std::string& s, const std::string& end)
	{
		return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
	}

	/* ---------------------------------------------------------------- the console */

	struct Firmware
	{
		uint32_t Major;
		std::string Name, Hash;
	};
	const Firmware Fw21 = { 21, "21.0.0", "a1b2c3d4e5f60718293a4b5c6d7e8f9001122334" };
	const Firmware Fw22 = { 22, "22.0.0", "ffeeddccbbaa99887766554433221100aabbccdd" };

	const std::string Contents = "/atmosphere/contents/";
	const std::string Home = Contents + "0100000000001000/";
	const std::string Module = Contents + "00FF007468656D65/";
	const std::string Config = "/config/clearpane/";
	const std::string GuardList = Config + "guard.txt";
	const std::string Record = Config + "installed.json";
	const std::string LockPatch = "/atmosphere/exefs_patches/NxThemesInstaller/B17D.ips";

	const Bytes GuardNsp = Text("PFS0 a boot module CLEARPANE_GUARD:2= and more");
	const Bytes OldGuardNsp = Text("PFS0 a boot module CLEARPANE_GUARD:1= and more");
	const Bytes OtherNsp = Text("PFS0 a boot module THEME_SYMODULE:3= and more");

	bool lockPatchAvailable = true;            // NXThemes Installer has its lock-screen patch for this HOME Menu
	std::map<std::string, std::string> misses; // a part that can't be built: its archive, by style ("*": none of them can)

	Bytes VersionFile(const std::string& hash)
	{
		Bytes v(0x40, 0);
		std::copy(hash.begin(), hash.end(), v.begin());
		return v;
	}

	// The firmware the console runs and what System Settings > Themes is set to ("" if it can't be read)
	void Console(const Firmware& fw, const std::string& setting)
	{
		hos::Version = { fw.Major, 0, 0 };
		const auto v = VersionFile(fw.Hash);
		std::copy(v.begin(), v.end(), hos::VersionHash.begin());
		Clearpane::TestSystemStyle = setting;
	}

	/* ---------------------------------------------------------------- the card */

	void ReadTree(const std::string& dir, Files& out)
	{
		bool empty = true;
		for (const auto& e : std::filesystem::directory_iterator("F:" + dir + "/"))
		{
			empty = false;
			const std::string path = dir + "/" + e.path().filename().string();
			if (e.is_directory())
				ReadTree(path, out);
			else
				out[path] = fs::OpenFile("F:" + path);
		}
		if (empty)
			out[dir + "/"] = {};
	}

	Files Card()
	{
		Files out;
		ReadTree("", out);
		return out;
	}

	void SetCard(const Files& files)
	{
		std::filesystem::remove_all("F:");
		std::filesystem::create_directories("F:");
		std::string made;
		for (const auto& [path, data] : files)
		{
			const std::string file = "F:" + path;
			const std::string dir = file.substr(0, file.find_last_of('/'));
			if (dir != made)
				std::filesystem::create_directories(dir);
			made = dir;
			if (path.back() == '/')
				continue;
			FILE* f = std::fopen(file.c_str(), "wb");
			if (!f || (!data.empty() && std::fwrite(data.data(), 1, data.size(), f) != data.size()))
				throw std::runtime_error("can't write " + file);
			std::fclose(f);
		}
	}

	Files Over(Files base, const Files& more)
	{
		for (const auto& [path, data] : more)
			base[path] = data;
		return base;
	}

	Files Without(Files files, const std::string& prefix)
	{
		for (auto it = files.begin(); it != files.end();)
			it = it->first.compare(0, prefix.size(), prefix) == 0 ? files.erase(it) : std::next(it);
		return files;
	}

	void Same(const Files& got, const Files& want, const std::string& what)
	{
		checks++;
		std::string diffs;
		int n = 0;
		const auto diff = [&](const std::string& s) {
			if (++n <= 6)
				diffs += "\n      " + s;
		};
		for (const auto& [path, data] : want)
		{
			const auto it = got.find(path);
			if (it == got.end())
				diff("missing: " + path);
			else if (it->second != data)
				diff("different: " + path);
		}
		for (const auto& [path, data] : got)
			if (!want.count(path))
				diff("not expected: " + path);
		if (n)
			Fail(what + ": " + std::to_string(n) + " differences" + diffs);
	}

	// The card as it is without its record, which is compared on its own
	Files CardWithoutRecord()
	{
		auto card = Card();
		card.erase(Record);
		return card;
	}

	ClearpaneRecord::Record ReadRecord()
	{
		const auto raw = fs::OpenFile("F:" + Record);
		return ClearpaneRecord::Parse(std::string(raw.begin(), raw.end()), "");
	}

	// Layout archives and version_hash.bin in place: what can stop an app from starting on another firmware
	std::vector<std::string> ArchivesInPlace(const Files& card)
	{
		std::vector<std::string> out;
		for (const auto& [path, data] : card)
			if (path.compare(0, Contents.size(), Contents) == 0 && (EndsWith(path, ".szs") || EndsWith(path, "/version_hash.bin")))
				out.push_back(path);
		return out;
	}

	// 1.0.0's guard calls a list of version 2 damaged, so none may be there before the new guard is
	bool OldGuardWithNewList(const Files& card)
	{
		const auto nsp = card.find(Module + "exefs.nsp");
		if (nsp == card.end() || nsp->second != OldGuardNsp)
			return false;
		return std::any_of(card.begin(), card.end(), [](const auto& f) {
			return EndsWith(f.first, "/guard.txt") && Has(std::string(f.second.begin(), f.second.end()), "clearpane-guard 2\n");
		});
	}

	bool GuardOn(const Files& card)
	{
		const auto nsp = card.find(Module + "exefs.nsp");
		return nsp != card.end() && card.count(Module + "flags/boot2.flag") &&
			Has(std::string(nsp->second.begin(), nsp->second.end()), "CLEARPANE_GUARD:");
	}

	// Starts the console: the boot guard runs if it's there and switched on, then the app sees this firmware and setting
	GuardResult Boot(const Firmware& fw, const std::string& setting)
	{
		Console(fw, setting);
		GuardResult r = {};
		if (!GuardOn(Card()))
			return r;
		GuardFirmware g = {};
		g.known = true;
		std::snprintf(g.hash, sizeof(g.hash), "%s", fw.Hash.c_str());
		std::snprintf(g.display, sizeof(g.display), "%s", fw.Name.c_str());
		std::copy(fw.Hash.begin(), fw.Hash.end(), g.raw);
		g.style = setting == "light" ? GUARD_STYLE_LIGHT : setting == "dark" ? GUARD_STYLE_DARK : GUARD_STYLE_UNKNOWN;
		glog_reset();
		guard_run(&g, &r);
		return r;
	}

	// After a start with the guard on: every archive in place is on the active list, and that's for this firmware
	void Guarded(const Firmware& fw, const std::string& what)
	{
		const auto card = Card();
		const auto archives = ArchivesInPlace(card);
		std::string list;
		if (const auto it = card.find(GuardList); it != card.end())
			list.assign(it->second.begin(), it->second.end());
		checks++;
		if (!list.empty() && !Has(list, "\nhash " + fw.Hash + "\n"))
			Fail(what + ": the active list is another firmware's");
		for (const auto& a : archives)
			if (!Has(list, "\n" + a + "\n"))
			{
				Fail(what + ": not on the active list: " + a);
				break;
			}
	}

	/* ---------------------------------------------------------------- the theme */

	struct Archive
	{
		uint64_t Title;
		std::string Tid, Path; // "/lyt/..."
		Bytes Original;        // the console's own, compressed
		std::map<std::string, Bytes> Styled; // unpacked, by style

		std::string OnCard() const { return Contents + Tid + "/romfs" + Path; }
	};
	std::vector<Archive> archives;

	// Data like a layout archive's: names that come back, runs of zeros, some noise
	Bytes MakeData(unsigned seed, size_t size)
	{
		static const char* names[] = { "P_BtnBase", "N_Root", "T_Title", "anim/BtnNav_Root_Focus.bflan", "M_Card", "txl1mat1" };
		std::mt19937 rng(seed);
		Bytes d;
		while (d.size() < size)
		{
			switch (rng() % 3)
			{
			case 0:
			{
				const std::string s = names[rng() % 6];
				d.insert(d.end(), s.begin(), s.end());
				break;
			}
			case 1:
				d.insert(d.end(), 4 + rng() % 60, 0);
				break;
			default:
				for (unsigned n = 1 + rng() % 12; n; n--)
					d.push_back((uint8_t)rng());
			}
		}
		d.resize(size);
		return d;
	}

	void PutU32(Bytes& b, size_t v)
	{
		for (int i = 0; i < 4; i++)
			b.push_back((uint8_t)(v >> (8 * i)));
	}

	// The delta format of scripts/patchset.py in the theme project (see ApplyDelta)
	Bytes MakeDelta(const Bytes& orig, const Bytes& result)
	{
		Bytes raw = { 'C', 'P', 'D', '1' };
		PutU32(raw, orig.size());
		PutU32(raw, result.size());
		for (size_t i = 0; i < result.size();)
		{
			size_t same = 0, fill = 1;
			while (i + same < result.size() && i + same < orig.size() && result[i + same] == orig[i + same])
				same++;
			while (i + fill < result.size() && result[i + fill] == result[i])
				fill++;
			if (same >= 8)
			{
				raw.push_back(1);
				PutU32(raw, i);
				PutU32(raw, same);
				i += same;
			}
			else if (fill >= 8)
			{
				raw.push_back(3);
				raw.push_back(result[i]);
				PutU32(raw, fill);
				i += fill;
			}
			else
			{
				const size_t n = std::min<size_t>(8, result.size() - i);
				raw.push_back(2);
				PutU32(raw, n);
				raw.insert(raw.end(), result.begin() + (long)i, result.begin() + (long)(i + n));
				i += n;
			}
		}
		raw.push_back(0);
		uLongf len = compressBound((uLong)raw.size());
		Bytes packed(len);
		if (compress(packed.data(), &len, raw.data(), (uLong)raw.size()) != Z_OK)
			throw std::runtime_error("compress failed");
		Bytes out = { 'C', 'P', 'D', 'Z' };
		PutU32(out, raw.size());
		out.insert(out.end(), packed.begin(), packed.begin() + (long)len);
		return out;
	}

	std::string BuildId(uint64_t title)
	{
		std::array<uint8_t, 32> id;
		id.fill((uint8_t)title);
		return hactool::BuildIDToString(id);
	}

	// romfs:/ of the app: the patch set for 21.0.0, the parts' index, the font, the boot guard
	void MakeRomfs()
	{
		const auto put = [](const std::string& path, const Bytes& data) {
			const std::string file = "./romfs/" + path;
			std::filesystem::create_directories(file.substr(0, file.find_last_of('/')));
			fs::WriteFile(file, data);
		};
		struct Title
		{
			uint64_t Id;
			const char* Tid;
			const char* Name;
			std::vector<std::string> Paths;
		};
		const std::vector<Title> titles = {
			{ 0x0100000000001000, "0100000000001000", "HOME Menu", { "/lyt/ResidentMenu.szs", "/lyt/Entrance.szs", "/lyt/common.szs" } },
			{ 0x0100000000001013, "0100000000001013", "User page", { "/lyt/MyPage.szs" } },
			{ 0x010000000000100C, "010000000000100C", "Pop-ups", { "/lyt/Qst.szs" } } };

		json set;
		set["format"] = 3;
		set["firmware"] = Fw21.Name;
		unsigned seed = 1;
		for (const auto& t : titles)
		{
			json jt;
			jt["title"] = t.Tid;
			jt["name"] = t.Name;
			jt["build_id"] = BuildId(t.Id);
			for (const auto& path : t.Paths)
			{
				Archive a;
				a.Title = t.Id;
				a.Tid = t.Tid;
				a.Path = path;
				const auto original = MakeData(seed, 1600 + 8 * seed);
				a.Original = Yaz0::Compress(original, 3, 0x2000);
				json jf;
				jf["path"] = path;
				jf["size"] = a.Original.size();
				jf["sha256"] = Clearpane::Sha256Hex(a.Original);
				for (const std::string style : { "dark", "light" })
				{
					auto styled = original;
					for (size_t i = 40 + seed; i + 200 < styled.size(); i += 311)
						std::fill_n(styled.begin() + (long)i, 24, (uint8_t)(style == "dark" ? 0x1C : 0xF2));
					const auto extra = MakeData(1000 + seed + (style == "dark" ? 0 : 500), 96);
					styled.insert(styled.end(), extra.begin(), extra.end());
					a.Styled[style] = styled;
					const std::string delta = Fw21.Name + (style == "dark" ? "/" : "/light/") + t.Tid + "/" +
						path.substr(path.find_last_of('/') + 1) + ".cpd";
					put("clearpane/" + delta, MakeDelta(original, styled));
					json js;
					js["result_size"] = styled.size();
					js["result_sha256"] = Clearpane::Sha256Hex(styled);
					js["align"] = 0x2000;
					js["delta"] = delta;
					jf[style] = js;
				}
				jt["files"].push_back(jf);
				archives.push_back(a);
				seed++;
			}
			const std::string fade = std::string(t.Tid) + ".ips";
			put("clearpane/21.0.0/fade/" + fade, Text("fade for " + std::string(t.Name)));
			jt["fade"]["dest"] = "atmosphere/exefs_patches/clearpane_fade/" + fade;
			jt["fade"]["file"] = "21.0.0/fade/" + fade;
			set["titles"].push_back(jt);
		}
		const auto ttf = MakeData(77, 1000);
		put("clearpane/font/Font.ttf", ttf);
		set["font"]["file"] = "font/Font.ttf";
		set["font"]["sha256"] = Clearpane::Sha256Hex(ttf);
		put("clearpane/21.0.0.json", Text(set.dump(1)));
		put("clearpane/parts/parts.json", Text(set["font"].dump())); // only its being there counts, and the font
		put("sysmodule/ThemeSysmodule.nsp", GuardNsp);
		put("sysmodule/toolbox.json", Text("{\"name\": \"Clearpane\"}"));
	}

	/* ---------------------------------------------------------------- cards to start from */

	// A card without Clearpane: another mod, NXThemes Installer's module and its lock-screen patch
	Files Clean()
	{
		return {
			{ Contents + "01006A800016E000/romfs/mod.bin", Text("another mod") },
			{ LockPatch, Text("lock patch") },
			{ Module + "exefs.nsp", OtherNsp },
			{ Module + "toolbox.json", Text("{\"name\": \"NXThemes\"}") },
			{ Module + "flags/boot2.flag", {} },
			{ "/config/other/settings.ini", Text("kept") },
			{ "/themes/systemData/", {} },
		};
	}

	// ... and with NXThemes Installer's module kept for Remove
	Files CleanWithKeptModule()
	{
		auto card = Clean();
		card[Config + "replaced-module/exefs.nsp"] = card[Module + "exefs.nsp"];
		card[Config + "replaced-module/toolbox.json"] = card[Module + "toolbox.json"];
		card[Config + "replaced-module/boot2.flag"] = card[Module + "flags/boot2.flag"];
		return card;
	}

	std::string OnCard(const std::string& path)
	{
		return path.compare(0, 2, "F:") == 0 ? path.substr(2) : path;
	}

	// What an install puts on the card: the shared files, one style in place ("" for none), the others stored
	Files Expected(const Clearpane::Prepared& p, const std::string& active)
	{
		Files out;
		for (const auto& f : p.Files)
			out[OnCard(f.Path)] = f.Data;
		for (const auto& s : p.Styles)
		{
			const std::string set = s.Style == active ? "" : Config + "sets/" + p.Id.Hash + "-" + s.Style;
			for (const auto& f : s.Files)
				out[set + OnCard(f.Path)] = f.Data;
			out[s.Style == active ? GuardList : set + "/guard.txt"] = Text(s.List);
		}
		return out;
	}

	Files Installed(const Clearpane::Prepared& p, const std::string& active)
	{
		return Over(CleanWithKeptModule(), Expected(p, active));
	}

	// As the app does it: the page reads the status first, then builds, then writes
	Clearpane::Prepared Install(Kind kind = Kind::Full, std::string* message = nullptr)
	{
		Clearpane::ReadStatus();
		auto p = Clearpane::Prepare(kind);
		const auto msg = Clearpane::Write(p);
		if (message)
			*message = msg;
		return p;
	}

	// What Clearpane 1.0.0 left: one style, list version 1, record format 3, the first boot guard; and a set it stored for
	// firmware 22.0.0 in sets/<hash>. stored22: that set's files, which an install for 21.0.0 leaves alone.
	Files Card100(Files* stored22 = nullptr)
	{
		auto card = CleanWithKeptModule();
		json record;
		record["format"] = 3;
		record["app"] = "Clearpane";
		record["guard"] = true;
		Files stored;
		for (const auto* fw : { &Fw21, &Fw22 })
		{
			const bool here = fw == &Fw21;
			Files guarded, shared;
			for (const auto& a : archives)
				if (here || a.Tid == "0100000000001013")
					guarded[a.OnCard()] = Yaz0::Compress(MakeData((unsigned)a.Path.size() + fw->Major, 800), 3, 0x2000);
			if (here)
				guarded[Contents + "0100000000001013/romfs/lyt/Old.szs"] = Text("an archive 1.1.0 doesn't have");
			guarded[Home + "version_hash.bin"] = VersionFile(fw->Hash);
			shared["/atmosphere/exefs_patches/clearpane_fade/0100000000001013.ips"] = Text("1.0.0's fade");
			if (here)
				shared["/atmosphere/exefs_patches/clearpane_fade/old.ips"] = Text("a fade patch 1.1.0 doesn't have");
			shared[Contents + "0100000000000811/romfs/nintendo_udsg-r_std_003.bfttf"] = Text("1.0.0's font");
			shared[Contents + "0100000000000811/fsmitm.flag"] = {};
			shared[Module + "exefs.nsp"] = OldGuardNsp;
			shared[Module + "toolbox.json"] = Text("{\"name\": \"Clearpane\"}");
			shared[Module + "flags/boot2.flag"] = Text("a");

			std::string list = "clearpane-guard 1\nhash " + fw->Hash + "\nfirmware " + fw->Name + "\n";
			json entry;
			entry["firmware"] = fw->Name;
			entry["hash"] = fw->Hash;
			entry["kind"] = here ? "full" : "parts";
			entry["complete"] = true;
			entry["app_version"] = "1.0.0";
			for (const auto* files : { &guarded, &shared })
				for (const auto& [path, data] : *files)
				{
					json f;
					f["path"] = "F:" + path;
					f["size"] = data.size();
					f["sha256"] = Clearpane::Sha256Hex(data);
					entry["files"].push_back(f);
				}
			record["installs"].push_back(entry);
			for (const auto& [path, data] : guarded)
				list += path + "\n";
			list += "end\n";
			if (here)
			{
				card = Over(Over(card, guarded), shared);
				card[GuardList] = Text(list);
			}
			else
			{
				for (const auto& [path, data] : guarded)
					stored[Config + "sets/" + fw->Hash + path] = data;
				stored[Config + "sets/" + fw->Hash + "/guard.txt"] = Text(list);
			}
		}
		card = Over(card, stored);
		card[Record] = Text(record.dump(1));
		if (stored22)
			*stored22 = stored;
		return card;
	}

	/* ---------------------------------------------------------------- groups */

	void TestYaz0()
	{
		scene = "compressor";
		// Too short to compress: Yaz0::Compress writes the last byte of these past its buffer's end and loses it
		for (const char* s : { "a", "ab", "abc" })
			CHECK(Yaz0::Decompress(ClearpaneYaz0::Compress(Text(s), 0x2000)) == Text(s));

		std::vector<Bytes> inputs = { Text("aaaaaaaaaaaaaaaaaaaaaaaa"), Bytes(5000, 0), Bytes(0x111 * 3 + 2, 7) };
		for (unsigned i = 0; i < 6; i++)
			inputs.push_back(MakeData(i + 1, 20000 + 777 * i));
		std::mt19937 rng(5);
		Bytes noise(4096), few(30000);
		for (auto& b : noise)
			b = (uint8_t)rng();
		for (auto& b : few)
			b = (uint8_t)(rng() % 3); // long searches: every position has many candidates
		inputs.push_back(noise);
		inputs.push_back(few);
		for (const auto& d : inputs)
		{
			Bytes padded = d;
			padded.reserve(d.size() + 16); // Yaz0::Compress looks up to two bytes past the end
			const auto want = Yaz0::Compress(padded, 3, 0x2000);
			const auto got = ClearpaneYaz0::Compress(d, 0x2000);
			CHECK(got == want);
			CHECK(Yaz0::Decompress(got) == d);
		}
	}

	void CheckRecord(const Clearpane::Prepared& p, size_t entries)
	{
		const auto rec = ReadRecord();
		CHECK(rec.Entries.size() == entries);
		const auto* e = ClearpaneRecord::Find(rec, p.Id.Firmware, p.Id.Hash);
		CHECK(e != nullptr);
		if (!e)
			return;
		CHECK(e->Complete && ClearpaneRecord::FileCount(*e) == p.FileCount() && e->Styles.size() == p.Styles.size());
		for (const auto& s : p.Styles)
			for (const auto& f : s.Files)
				CHECK(ClearpaneRecord::IsOurs(rec, f.Path, Clearpane::Sha256Hex(f.Data)));
		for (const auto& f : p.Files)
			CHECK(ClearpaneRecord::IsOurs(rec, f.Path, Clearpane::Sha256Hex(f.Data)));
	}

	int renames = 0; // files put in place outside Clearpane's own folder

	void CountRenames(const char* what, const std::string& path)
	{
		renames += std::string(what) == "rename" && !Has(path, Config);
	}

	void TestInstall()
	{
		scene = "install";
		SetCard(Clean());
		Console(Fw21, "dark");
		CHECK(!Clearpane::ReadStatus().Installed);
		std::string msg;
		const auto p = Install(Kind::Full, &msg);
		CHECK(p.Active == "dark" && p.Styles.size() == 2 && p.Styles[0].Style == "dark" && p.Styles[1].Style == "light");
		CHECK(Has(msg, "in both styles, dark and light (" + std::to_string(p.FileCount()) + " files)"));
		for (const auto& s : p.Styles)
		{
			CHECK(s.Files.size() == archives.size() + 1);
			for (size_t i = 0; i < archives.size(); i++)
			{
				CHECK(s.Files[i].Path == "F:" + archives[i].OnCard());
				CHECK(Yaz0::Decompress(s.Files[i].Data) == archives[i].Styled.at(s.Style));
			}
			CHECK(s.Files.back().Path == "F:" + Home + "version_hash.bin" && s.Files.back().Data == VersionFile(Fw21.Hash));
			CHECK(s.List.compare(0, 30, "clearpane-guard 2\nhash " + Fw21.Hash, 0, 30) == 0 && Has(s.List, "\nstyle " + s.Style + "\n"));
		}
		Same(CardWithoutRecord(), Installed(p, "dark"), "the card");
		CheckRecord(p, 1);

		auto s = Clearpane::ReadStatus();
		CHECK(s.Installed && s.RecordError.empty() && s.Installs.size() == 1 && s.Installs[0].Complete);
		CHECK(s.Installs[0].Files == p.FileCount() && s.Installs[0].Kind == "full");
		CHECK(s.Guard == Clearpane::GuardModule::On && s.ListActive && s.ListMatches && !s.ListDamaged);
		CHECK(s.ListStyle == "dark" && s.SystemStyle == "dark" && s.StoredStyles == std::vector<std::string>{ "light" } && s.Stored.empty());
		CHECK(Clearpane::ChangedFiles().empty());

		// Installing the same thing again changes nothing, and doesn't write what's already right
		const auto before = Card();
		renames = 0;
		Clearpane::TestStep = CountRenames;
		Install();
		Clearpane::TestStep = nullptr;
		CHECK(renames == 0);
		Same(Card(), before, "installed again");
	}

	void TestSwitching()
	{
		scene = "switching";
		SetCard(Clean());
		Console(Fw21, "dark");
		const auto p = Install();
		auto r = Boot(Fw21, "dark");
		CHECK(r.swap == GUARD_SWAP_NONE);
		Same(CardWithoutRecord(), Installed(p, "dark"), "nothing to do");

		Clearpane::TestSystemStyle = "light"; // changed, not restarted yet
		auto s = Clearpane::ReadStatus();
		CHECK(s.SystemStyle == "light" && s.ListStyle == "dark");

		r = Boot(Fw21, "light");
		CHECK(r.swap == GUARD_SWAP_DONE && r.now == GUARD_STYLE_LIGHT);
		Same(CardWithoutRecord(), Installed(p, "light"), "dark to light");
		s = Clearpane::ReadStatus();
		CHECK(s.ListStyle == "light" && s.StoredStyles == std::vector<std::string>{ "dark" } && s.ListMatches);
		CHECK(Clearpane::ChangedFiles().empty());

		r = Boot(Fw21, "");
		CHECK(r.swap == GUARD_SWAP_NONE);
		Same(CardWithoutRecord(), Installed(p, "light"), "setting unknown");

		// A firmware update puts both styles aside, and back when that firmware runs again
		r = Boot(Fw22, "light");
		CHECK(r.list == GUARD_LIST_OTHER);
		Same(CardWithoutRecord(), Installed(p, ""), "another firmware");
		s = Clearpane::ReadStatus();
		CHECK(!s.ListActive && s.StoredStyles.empty() && s.Stored == std::vector<std::string>{ "21.0.0" });
		std::string reason;
		CHECK(Clearpane::Offer(reason) == Kind::Parts);
		Boot(Fw21, "dark");
		Same(CardWithoutRecord(), Installed(p, "dark"), "back again in the setting's style");

		// Installing with the setting changed but not restarted: the new style goes in place at once
		Clearpane::TestSystemStyle = "light";
		const auto again = Install();
		CHECK(again.Active == "light");
		Same(CardWithoutRecord(), Installed(p, "light"), "installed in the other style");

		// The setting can't be read: the style in place stays
		Clearpane::TestSystemStyle = "";
		CHECK(Install().Active == "light");
		SetCard(Clean());
		CHECK(Install().Active == "dark");
	}

	void TestRemove()
	{
		scene = "remove";
		SetCard(Clean());
		Console(Fw21, "dark");
		const auto p = Install();
		const auto card = Card();
		const std::string shared = std::to_string(p.Files.size()), style = std::to_string(p.Styles[0].Files.size());
		auto msg = Clearpane::Remove(true);
		CHECK(Has(msg, "Clearpane is removed (" + std::to_string(p.Files.size() + p.Styles[0].Files.size()) + " files, and " + style +
			" the boot guard kept aside). NXThemes Installer's own boot module is back."));
		Same(Card(), Clean(), "from dark");
		CHECK(!Clearpane::ReadStatus().Installed);

		SetCard(card);
		Boot(Fw21, "light");
		Clearpane::Remove(false);
		Same(Card(), Clean(), "from light, keeping changed files (there are none)");

		SetCard(card);
		Boot(Fw22, "dark");
		msg = Clearpane::Remove(true);
		CHECK(Has(msg, "(" + shared + " files, and " + std::to_string(2 * p.Styles[0].Files.size()) + " the boot guard kept aside)"));
		Same(Card(), Clean(), "while switched off");

		// Another theme replaced one of the HOME Menu's files: it can stay, and NXThemes Installer's own check, which
		// deletes a theme of unknown version, then has to find its version_hash.bin
		SetCard(card);
		const std::string home = Home + "romfs/lyt/ResidentMenu.szs";
		const auto theirs = Over(card, { { home, Text("another theme") } });
		SetCard(theirs);
		CHECK(Clearpane::ChangedFiles() == std::vector<std::string>{ home });
		msg = Clearpane::Remove(false);
		CHECK(Has(msg, "These files were kept, and nothing records them now:\n" + home));
		const auto left = Over(Clean(), { { home, Text("another theme") }, { Home + "version_hash.bin", VersionFile(Fw21.Hash) } });
		Same(Card(), left, "keeping another theme's file");
		SetCard(theirs);
		Clearpane::Remove(true);
		Same(Card(), Clean(), "deleting another theme's file");

		// Another boot module in the guard's place stays where it is
		const auto other = Over(card, { { Module + "exefs.nsp", Text("someone's module THEME_SYMODULE:4=") } });
		SetCard(other);
		CHECK(Clearpane::ReadStatus().Guard == Clearpane::GuardModule::Other && Clearpane::ChangedFiles().empty());
		Clearpane::Remove(true);
		Same(Card(), Over(Clean(), { { Module + "exefs.nsp", other.at(Module + "exefs.nsp") },
			{ Module + "toolbox.json", other.at(Module + "toolbox.json") }, { Module + "flags/boot2.flag", other.at(Module + "flags/boot2.flag") } }),
			"another module in the guard's place");

		bool threw = false;
		try
		{
			SetCard(Clean());
			Clearpane::Remove(true);
		}
		catch (const std::exception&)
		{
			threw = true;
		}
		CHECK(threw);
	}

	void TestUpgrade()
	{
		scene = "over 1.0.0";
		Files stored22;
		const auto old = Card100(&stored22);
		SetCard(old);
		Console(Fw21, "light");
		auto s = Clearpane::ReadStatus();
		CHECK(s.Installs.size() == 2 && s.Installs[0].Files == archives.size() + 2 + 7 && s.RecordError.empty());
		CHECK(s.ListMatches && s.ListStyle == "dark" && s.StoredStyles.empty() && s.Stored == std::vector<std::string>{ "22.0.0" });
		CHECK(Clearpane::ChangedFiles().empty());

		std::string msg;
		const auto p = Install(Kind::Full, &msg);
		CHECK(p.Active == "light" && Has(msg, " 2 files of the earlier install that this version doesn't use were deleted."));
		Same(CardWithoutRecord(), Over(Installed(p, "light"), stored22), "the card");
		CheckRecord(p, 2);
		const auto rec = ReadRecord();
		const auto* e = ClearpaneRecord::Find(rec, Fw22.Name, Fw22.Hash);
		CHECK(e && e->Kind == "parts" && e->Complete && e->Styles.size() == 1 && e->Styles.at("dark").size() == 2 && e->Files.size() == 6);

		// 1.0.0's set for 22.0.0 comes back as dark, whatever the setting; 21.0.0's two go to their sets
		auto r = Boot(Fw22, "light");
		CHECK(r.now == GUARD_STYLE_DARK);
		Guarded(Fw22, "1.0.0's stored set");
		s = Clearpane::ReadStatus();
		CHECK(s.ListMatches && s.ListStyle == "dark" && s.StoredStyles.empty() && s.Stored == std::vector<std::string>{ "21.0.0" });
		Boot(Fw21, "light");
		Same(Without(CardWithoutRecord(), Config + "sets/" + Fw22.Hash), Installed(p, "light"), "back on 21.0.0");
		Clearpane::Remove(true);
		Same(Card(), Clean(), "removed");

		// 1.0.0's install can be removed as it is
		SetCard(old);
		Clearpane::Remove(true);
		Same(Card(), Clean(), "removing 1.0.0's install");
	}

	void TestTwoFirmwares()
	{
		scene = "two firmwares";
		SetCard(Clean());
		Console(Fw21, "dark");
		const auto p21 = Install();

		// 22.0.0 starts with the guard switched off, so 21.0.0's files are still in place when the parts go in
		auto card = Card();
		card.erase(Module + "flags/boot2.flag");
		SetCard(card);
		Boot(Fw22, "light");
		auto s = Clearpane::ReadStatus();
		CHECK(s.Guard == Clearpane::GuardModule::Off && s.ListActive && !s.ListMatches && s.ListFirmware == "21.0.0");
		std::string msg;
		const auto p22 = Install(Kind::Parts, &msg);
		CHECK(Has(msg, "Clearpane's parts are installed for firmware 22.0.0 in both styles"));
		Same(CardWithoutRecord(), Over(Over(CleanWithKeptModule(), Expected(p21, "")), Expected(p22, "light")), "parts over another firmware's files");
		CheckRecord(p22, 2);
		s = Clearpane::ReadStatus();
		CHECK(s.ListMatches && s.ListStyle == "light" && s.StoredStyles == std::vector<std::string>{ "dark" } &&
			s.Stored == std::vector<std::string>{ "21.0.0" });

		Boot(Fw21, "light");
		Guarded(Fw21, "back on 21.0.0");
		s = Clearpane::ReadStatus();
		CHECK(s.ListMatches && s.ListStyle == "light" && s.Stored == std::vector<std::string>{ "22.0.0" });
		const auto both = Card();
		Clearpane::Remove(true);
		Same(Card(), Clean(), "removing both");

		// The guard's test switch: Clearpane and the guard see firmware "test", which gets the parts
		SetCard(both);
		fs::WriteFile("F:" + Config + "guard-test-mismatch", Bytes());
		Boot(Fw21, "dark");
		s = Clearpane::ReadStatus();
		CHECK(s.TestSwitch && s.Running.Firmware == "test" && !s.ListActive && s.Stored.size() == 2);
		const auto pt = Install(Kind::Parts);
		CHECK(pt.Id.Hash == "clearpanetest" && ReadRecord().Entries.size() == 3);
		std::filesystem::remove("F:" + Config + "guard-test-mismatch");
		Boot(Fw21, "dark");
		s = Clearpane::ReadStatus();
		CHECK(s.ListMatches && s.ListStyle == "dark" && s.Stored.size() == 2);
		Clearpane::Remove(true);
		Same(Card(), Clean(), "removing all three");
	}

	void TestPartsThatDiffer()
	{
		// None of them fits in light: dark goes in, whatever the setting
		scene = "parts in one style";
		SetCard(Clean());
		Console(Fw22, "light");
		misses = { { "light", "*" } };
		std::string msg;
		const auto one = Install(Kind::Parts, &msg);
		CHECK(one.Active == "dark" && one.Styles.size() == 1 && Has(msg, " in the dark style ") && !Has(msg, "Basic Light"));
		Same(CardWithoutRecord(), Installed(one, "dark"), "one style only");
		const auto r = Boot(Fw22, "light");
		CHECK(r.swap == GUARD_SWAP_MISSING);
		Same(CardWithoutRecord(), Installed(one, "dark"), "one style only, restarted");

		// Each style lacks a screen the other has. The archive only the other style has never stays in place, where the
		// active list wouldn't cover it: not after a switch, and not when installing after the setting changed.
		scene = "parts that differ";
		SetCard(Clean());
		Console(Fw22, "dark");
		misses = { { "dark", "/lyt/MyPage.szs" }, { "light", "/lyt/common.szs" } };
		const auto p = Install(Kind::Parts);
		CHECK(p.Styles.size() == 2 && p.Styles[0].Files.size() == 4 && p.Styles[1].Files.size() == 4);
		Same(CardWithoutRecord(), Installed(p, "dark"), "installed");
		Boot(Fw22, "light");
		Same(CardWithoutRecord(), Installed(p, "light"), "switched");
		Clearpane::TestSystemStyle = "dark";
		Install(Kind::Parts, &msg);
		CHECK(!Has(msg, "deleted"));
		Same(CardWithoutRecord(), Installed(p, "dark"), "installed in the other style");
		Clearpane::Remove(true);
		Same(Card(), Clean(), "removed");
		misses.clear();
	}

	void TestLists()
	{
		scene = "guard lists";
		const std::string path = Home + "romfs/lyt/ResidentMenu.szs\n";
		const std::string first = "clearpane-guard 1\nhash " + Fw21.Hash + "\nfirmware 21.0.0\n";
		const std::string second = "clearpane-guard 2\nhash " + Fw21.Hash + "\nfirmware 21.0.0\n";
		const std::vector<std::pair<std::string, bool>> lists = {
			{ first + path + "end\n", false },
			{ second + "style dark\n" + path + "end\n", false },
			{ second + "style light\r\n" + path + "end", false },
			{ "", true },
			{ "clearpane-guard 2\n", true },
			{ second + "style dark\n" + path, true },
			{ second + "style green\n" + path + "end\n", true },
			{ second + path + "end\n", true },
			{ first + "style dark\n" + path + "end\n", true },
			{ "clearpane-guard 3\nhash " + Fw21.Hash + "\nfirmware 21.0.0\nstyle dark\n" + path + "end\n", true },
			{ "clearpane-guard 2\nhash ../x\nfirmware 21.0.0\nstyle dark\n" + path + "end\n", true },
			{ "clearpane-guard 2\nfirmware 21.0.0\nstyle dark\n" + path + "end\n", true },
			{ second + "style dark\n" + path + "end\n" + path, true },
			{ second + "style dark\n" + Module + "exefs.nsp\nend\n", true },
			{ second + "style dark\n" + Home + "../../../bootloader/x.bin\nend\n", true },
			{ second + "style dark\n/atmosphere/contents/notatitle/romfs/lyt/x.szs\nend\n", true },
			{ second + "style dark\n/config/clearpane/installed.json\nend\n", true } };

		SetCard(Clean());
		Console(Fw21, "dark");
		Install();
		const auto installed = Card();
		for (size_t i = 0; i < lists.size(); i++)
		{
			scene = "guard lists, " + std::to_string(i);
			SetCard(Over(installed, { { GuardList, Text(lists[i].first) } }));
			CHECK(Clearpane::ReadStatus().ListDamaged == lists[i].second);
			const auto r = Boot(Fw21, "dark");
			CHECK((r.list == GUARD_LIST_DAMAGED) == lists[i].second);

			// Installing again sorts it out, before or after the guard put the files aside
			Install();
			Same(Card(), installed, "installed after the guard");
			SetCard(Over(installed, { { GuardList, Text(lists[i].first) } }));
			Install();
			Same(Card(), installed, "installed before the guard");
		}
	}

	void TestLockPatch()
	{
		scene = "lock patch";
		auto clean = Clean();
		clean.erase(LockPatch);
		clean["/atmosphere/exefs_patches/"] = {};
		SetCard(clean);
		Console(Fw21, "dark");
		lockPatchAvailable = false;
		CHECK(Clearpane::ReadStatus().LockPatchMissing);
		std::string msg;
		auto p = Install(Kind::Full, &msg);
		lockPatchAvailable = true;
		const std::string entrance = Home + "romfs/lyt/Entrance.szs";
		CHECK(Has(msg, "The lock screen was left as it is") && !Card().count(entrance));
		CHECK(p.Styles[0].Files.size() == archives.size() && p.Styles[1].Files.size() == archives.size());

		// Once it's there the lock screen goes in too. This install wrote the patch, so it stays recorded, and in place,
		// when installing again (1.0.0 deleted it then), and Remove takes it off.
		for (int i = 0; i < 2; i++)
		{
			p = Install();
			const auto card = Card();
			CHECK(card.count(entrance) && card.count(LockPatch));
			CHECK(std::any_of(p.Files.begin(), p.Files.end(), [](const auto& f) { return f.Path == "F:" + LockPatch; }));
			CHECK(!Clearpane::ReadStatus().LockPatchMissing);
		}
		Clearpane::Remove(true);
		Same(Card(), clean, "removed");
	}

	void TestMismatch()
	{
		scene = "not this full set";
		SetCard(Clean());
		Console(Fw21, "dark");
		const auto keep = archives[3].Original;
		archives[3].Original.back() ^= 1;
		bool mismatch = false;
		try
		{
			Clearpane::Prepare(Kind::Full);
		}
		catch (const Clearpane::MismatchError&)
		{
			mismatch = true;
		}
		archives[3].Original = keep;
		CHECK(mismatch);
		Same(Card(), Clean(), "nothing written");
	}

	/* ---------------------------------------------------------------- power cuts */

	struct PowerCut
	{
	}; // not a std::exception, so nothing in the app can catch it
	int step = 0, cutAt = 0;
	std::string cutWhat, cutPath;

	void OnStep(const char* what, const std::string& path)
	{
		if (++step != cutAt)
			return;
		cutWhat = what;
		cutPath = OnCard(path);
		throw PowerCut();
	}

	// Runs f with the power going before its n-th change to the card. False if it got through without one.
	bool Cut(int n, const std::function<void()>& f)
	{
		step = 0;
		cutAt = n;
		Clearpane::TestStep = OnStep;
		bool cut = false;
		try
		{
			f();
		}
		catch (const PowerCut&)
		{
			cut = true;
		}
		Clearpane::TestStep = nullptr;
		return cut;
	}

	// Remove, or if the record is gone already: nothing but a leftover in Clearpane's own folder
	void RemoveAll(const std::string& what)
	{
		if (Clearpane::ReadStatus().Installed)
		{
			Clearpane::Remove(true);
			Same(Card(), Clean(), what);
		}
		else
			Same(Without(Card(), Config), Clean(), what + " (no record)");
	}

	// Cuts Install off at every step. From each: a start on the same firmware in either style, then installing again gives
	// exactly what an install in one go gives; a start on the other firmware leaves nothing of this one's in place, and
	// Remove still cleans everything up.
	// gaps: the steps that leave an earlier install's files unguarded if the power goes right there. Both are the moment
	// between deleting a file and renaming the new one into its place: the boot guard's program, and its list.
	void CutInstall(const std::string& name, const Files& start, const Firmware& fw, const Firmware& other,
		const std::string& setting, Kind kind, int gaps)
	{
		scene = name;
		SetCard(start);
		Console(fw, setting);
		Clearpane::ReadStatus();
		auto p = Clearpane::Prepare(kind);
		Clearpane::Write(p);
		const auto done = Card();

		int cuts = 0, unguarded = 0;
		for (int n = 1;; n++)
		{
			SetCard(start);
			Console(fw, setting);
			if (!Cut(n, [&] { Clearpane::Write(p); }))
				break;
			cuts++;
			const auto cut = Card();
			const bool guard = GuardOn(cut);
			const std::string where = name + ", cut before step " + std::to_string(n) + " (" + cutWhat + " " + cutPath + "), then ";
			scene = where;
			CHECK(!OldGuardWithNewList(cut));
			for (const std::string style : { "dark", "light" })
			{
				scene = where + style;
				SetCard(cut);
				const auto r = Boot(fw, style);
				CHECK(r.stock != STOCK_DELETED);
				if (guard)
					Guarded(fw, "same firmware");
				Console(fw, setting);
				Install(kind);
				Same(Card(), done, "installed again");
			}

			scene = where + other.Name;
			SetCard(cut);
			Boot(other, setting);
			const auto inPlace = ArchivesInPlace(cut);
			if (GuardOn(start) && !inPlace.empty() && !(guard && cut.count(GuardList)))
			{
				unguarded++;
				CHECK(cutWhat == "rename" && (cutPath == Module + "exefs.nsp" || cutPath == GuardList));
			}
			else if (guard)
				Guarded(other, "the other firmware");
			else
				CHECK(inPlace.size() <= ArchivesInPlace(start).size()); // nothing new before the guard is on
			Boot(fw, setting);
			RemoveAll("removed");
		}
		scene = name;
		std::printf("  %s: %d steps, %d of them gaps\n", name.c_str(), cuts, unguarded);
		CHECK(cuts > 40 && unguarded == gaps);
	}

	// Cuts Remove off at every step. A start on the same firmware, or on another one, then Remove again, leaves the card as
	// it was before Clearpane; and no archive is ever in place without the guard.
	void CutRemove(const std::string& name, const Files& start, const Firmware& fw, const Firmware& other)
	{
		int cuts = 0;
		for (int n = 1;; n++)
		{
			SetCard(start);
			Console(fw, "dark");
			if (!Cut(n, [] { Clearpane::Remove(true); }))
				break;
			cuts++;
			const auto cut = Card();
			for (const auto* next : { &fw, &other })
			{
				scene = name + ", cut before step " + std::to_string(n) + " (" + cutWhat + " " + cutPath + "), then " + next->Name;
				SetCard(cut);
				CHECK(ArchivesInPlace(cut).empty() || (GuardOn(cut) && cut.count(GuardList)));
				const auto r = Boot(*next, "light");
				CHECK(r.stock != STOCK_DELETED);
				if (GuardOn(cut))
					Guarded(*next, "after the cut");
				RemoveAll("removed again");
			}
		}
		scene = name;
		std::printf("  %s: %d steps\n", name.c_str(), cuts);
		CHECK(cuts > 40);
	}

	Files InstalledCard(const Firmware& fw, const std::string& setting, Kind kind)
	{
		SetCard(Clean());
		Console(fw, setting);
		Install(kind);
		return Card();
	}

	// 21.0.0's full set in place, 22.0.0 running, and the guard didn't run in between
	Files OtherFirmwareCard()
	{
		auto card = InstalledCard(Fw21, "dark", Kind::Full);
		card.erase(Module + "flags/boot2.flag");
		return card;
	}
}

/* -------------------------------------------------------------------- what the app gets from elsewhere */

void DisplayLoading(const std::string&) {}
void DisplayLoading(std::initializer_list<std::string>) {}

std::unordered_map<std::string, std::vector<uint8_t>> hactool::ExtractFiles(uint64_t contentId, std::vector<std::string> files)
{
	std::unordered_map<std::string, std::vector<uint8_t>> out;
	for (const auto& a : archives)
		if (a.Title == contentId && std::find(files.begin(), files.end(), a.Path) != files.end())
			out[a.Path] = a.Original;
	return out;
}

std::array<uint8_t, 32> hactool::GetTitleBuildID(uint64_t contentID)
{
	std::array<uint8_t, 32> id;
	id.fill((uint8_t)contentID);
	return id;
}

std::string hactool::BuildIDToString(std::array<uint8_t, 32> data)
{
	std::string s;
	for (const auto b : data)
	{
		char two[3];
		std::snprintf(two, sizeof(two), "%02X", b);
		s += two;
	}
	return s;
}

const std::string& PatchMng::QlaunchBuildId()
{
	static const std::string id = "B17D";
	return id;
}

PatchMng::InstallResult PatchMng::EnsureInstalled()
{
	const std::string file = "F:" + LockPatch;
	if (fs::Exists(file))
		return InstallResult::Ok;
	if (!lockPatchAvailable)
		return InstallResult::MissingIps;
	std::filesystem::create_directories("F:/atmosphere/exefs_patches/NxThemesInstaller");
	fs::WriteFile(file, Text("lock patch"));
	return InstallResult::Ok;
}

bool ClearpaneParts::Available()
{
	return fs::Exists("./romfs/clearpane/parts/parts.json");
}

void ClearpaneParts::Font(std::string& file, std::string& sha256)
{
	const auto raw = fs::OpenFile("./romfs/clearpane/parts/parts.json");
	const json font = json::parse(std::string(raw.begin(), raw.end()));
	file = font.at("file").get<std::string>();
	sha256 = font.at("sha256").get<std::string>();
}

ClearpaneParts::Result ClearpaneParts::Build(bool lockPatchOk)
{
	Result res;
	for (const std::string style : { "dark", "light" })
	{
		const std::string miss = misses.count(style) ? misses.at(style) : "";
		for (const auto& a : archives)
		{
			if (a.Tid == "010000000000100C" || (a.Path == "/lyt/Entrance.szs" && !lockPatchOk) || miss == "*" || miss == a.Path)
				continue;
			res.Styles[style].push_back({ "F:" + a.OnCard(), Text(style + " part of " + a.Path) });
		}
	}
	res.Themed = { "HOME Menu", "User page" };
	res.LockSkipped = !lockPatchOk;
	return res;
}

int main(int argc, char** argv)
{
	const std::string group = argc > 1 ? argv[1] : "basics";
	char temp[] = "/tmp/clearpane-installtest.XXXXXX";
	if (!mkdtemp(temp))
	{
		std::perror("mkdtemp");
		return 2;
	}
	std::filesystem::current_path(temp);
	std::filesystem::create_directories("F:");
	gfs_posix_init((std::string(temp) + "/F:").c_str());
	fs::cfw::SetFolder("F:/atmosphere/");
	MakeRomfs();

	try
	{
		if (group == "basics")
		{
			CHECK(Clearpane::Sha256Hex(Text("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
			TestYaz0();
			TestInstall();
			TestSwitching();
			TestRemove();
			TestUpgrade();
			TestTwoFirmwares();
			TestPartsThatDiffer();
			TestLists();
			TestLockPatch();
			TestMismatch();
		}
		else if (group == "cut-new")
			CutInstall("first install", Clean(), Fw21, Fw22, "light", Kind::Full, 0);
		else if (group == "cut-upgrade")
			CutInstall("over 1.0.0", Card100(), Fw21, Fw22, "light", Kind::Full, 2);
		else if (group == "cut-style")
			CutInstall("into the other style", InstalledCard(Fw21, "dark", Kind::Full), Fw21, Fw22, "light", Kind::Full, 1);
		else if (group == "cut-parts")
		{
			misses = { { "dark", "/lyt/MyPage.szs" }, { "light", "/lyt/common.szs" } };
			CutInstall("into the other style, with other parts", InstalledCard(Fw22, "dark", Kind::Parts), Fw22, Fw21, "light", Kind::Parts, 1);
		}
		else if (group == "cut-firmware")
			CutInstall("over another firmware's files", OtherFirmwareCard(), Fw22, Fw21, "light", Kind::Parts, 0);
		else if (group == "cut-remove")
			CutRemove("remove", InstalledCard(Fw21, "dark", Kind::Full), Fw21, Fw22);
		else
			Fail("no such group: " + group);
	}
	catch (const std::exception& ex)
	{
		Fail(std::string("exception: ") + ex.what());
	}

	std::filesystem::current_path("/tmp");
	std::filesystem::remove_all(temp);
	std::printf("%s: %d checks, %d failed\n", group.c_str(), checks, failures);
	return failures || !checks ? 1 : 0;
}
