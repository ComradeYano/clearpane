// Added for Clearpane (2026-11-12): stage 5, see ClearpaneParts.hpp.
//
// romfs:/clearpane/parts/parts.json lists each part (its title, archive, files with SHA-256, edit lists) and the font.
// Per part: the theme part's files make an NxTheme; the console's original archive is read with the reader the full
// install uses; then, as NxEntry::DoInstall does for nxtheme version 9 and later: the background, the applet icons,
// the layout (with home's common.json on qlaunch's common.szs); then our animation edits; then SARC and Yaz0 as the
// stock installer packs. A change that doesn't fit this firmware is left out and counted; a part that can't be built
// at all is left out and named. Scripts/patchset.py's parts-check models this on the PC: on 21.0.0 the result equals the
// approved archives byte for byte.
// 1.1.0 (2026-12-23): parts.json format 2 holds each part in two styles, dark and light; each is built on its own from the
// same original, and what was left out is reported per style where they differ.
#include "ClearpaneParts.hpp"
#include "ClearpaneAnim.hpp"
#include "ClearpaneInstall.hpp"
#include "ClearpaneRecord.hpp"
#include "ClearpaneYaz0.hpp"
#include "hactool.hpp"
#include "../Dialogs.hpp"
#include "../fs.hpp"
#include "../Platform/PlatformFs.hpp"
#include "../SwitchThemesCommon/Common.hpp"
#include "../SwitchThemesCommon/NXTheme.hpp"
#include "../SwitchThemesCommon/Patcher.hpp"
#include "../SwitchThemesCommon/json.hpp"
#include "../SwitchThemesCommon/SarcLib/Sarc.hpp"
#include "../SwitchThemesCommon/SarcLib/Yaz0.hpp"
#include "../SwitchThemesCommon/Layouts/Patches.hpp"
#include "../SwitchThemesCommon/Layouts/Bflyt/Bflyt.hpp"
#include "../SwitchThemesCommon/Layouts/Bflyt/Grp1Pane.hpp"

#include <algorithm>
#include <exception>
#include <memory>
#include <stdexcept>
#include <variant>

using json = nlohmann::json;

namespace
{
	const std::string PartsDir = ASSET("clearpane/parts/");

	// A part in one style
	struct PartStyle
	{
		std::string Style;
		FileContainer Files;            // the theme part
		std::string Anims, CommonAnims; // its edit lists ("" if none)
	};

	struct Part
	{
		std::string Id, Name, Title, Archive;
		std::vector<PartStyle> Styles;
	};

	json Index()
	{
		const auto raw = fs::OpenFile(PartsDir + "parts.json");
		const json idx = json::parse(std::string(raw.begin(), raw.end()));
		if (idx.value("format", 0) != 2)
			throw std::runtime_error("This build's theme parts have an unknown format.");
		return idx;
	}

	std::vector<uint8_t> Checked(const std::string& path, const std::string& sha256)
	{
		auto data = fs::OpenFile(path);
		if (Clearpane::Sha256Hex(data) != ClearpaneRecord::Lower(sha256))
			throw std::runtime_error("This build's file " + path + " is damaged. Nothing was written.");
		return data;
	}

	std::vector<Part> LoadParts()
	{
		std::vector<Part> parts;
		// A named copy: a range-for over Index().at("parts") would read a destroyed temporary (C++20 doesn't extend a
		// temporary's life through a function returning a reference into it; 0.5.0 saw no parts at all because of it)
		const json idx = Index();
		for (const auto& e : idx.at("parts"))
		{
			Part p;
			p.Id = e.at("part").get<std::string>();
			p.Name = e.at("name").get<std::string>();
			p.Title = e.at("title").get<std::string>();
			p.Archive = e.at("archive").get<std::string>();
			for (const char* style : { "dark", "light" })
			{
				const json& js = e.at("styles").at(style);
				const std::string dir = PartsDir + js.at("dir").get<std::string>() + "/";
				const auto list = [&](const char* key) {
					if (!js.contains(key))
						return std::string();
					const json& l = js.at(key);
					const auto d = Checked(dir + l.at("file").get<std::string>(), l.at("sha256").get<std::string>());
					return std::string(d.begin(), d.end());
				};
				PartStyle s;
				s.Style = style;
				for (const auto& [name, sha] : js.at("files").items())
					s.Files[name] = Checked(dir + name, sha.get<std::string>());
				s.Anims = list("anims");
				s.CommonAnims = list("common_anims");
				p.Styles.push_back(std::move(s));
			}
			parts.push_back(std::move(p));
		}
		if (parts.empty())
			throw std::runtime_error("This build's list of theme parts is empty. Nothing was written.");
		return parts;
	}

	// Whether a layout in the archive has this group (one our layout patch adds; the engine leaves it out when its
	// panes aren't all there)
	bool HasGroup(const SARC::SarcData& sarc, const std::string& layout, const std::string& group)
	{
		const auto it = sarc.files.find(layout);
		if (it == sarc.files.end())
			return false;
		BflytFile lyt(it->second);
		bool found = false;
		lyt.FindPane([&](const Panes::PanePtr& p) {
			if (p->name == "grp1")
			{
				const auto g = std::dynamic_pointer_cast<Panes::Grp1Pane>(p);
				found = g && g->GroupName == group;
			}
			return found;
		});
		return found;
	}

	// Applies an edit list to the archive's animations; returns how many edits don't fit this firmware's files
	int ApplyEdits(SARC::SarcData& sarc, const std::string& list)
	{
		if (list.empty())
			return 0;
		const auto edits = ClearpaneAnim::Parse(list);
		int skipped = 0;
		for (const auto& t : edits.Tracks)
		{
			const auto it = sarc.files.find(t.Anim);
			try
			{
				if (it == sarc.files.end() || ClearpaneAnim::Hold(it->second, t) == 0)
					skipped++;
			}
			catch (const std::exception&)
			{
				skipped++;
			}
		}
		for (const auto& r : edits.Retargets)
		{
			const auto it = sarc.files.find(r.Anim);
			try
			{
				if (it == sarc.files.end() ||
					(!r.Group.empty() && !HasGroup(sarc, ClearpaneAnim::LayoutOf(r.Anim), r.Group)) ||
					!ClearpaneAnim::Apply(it->second, r))
					skipped++;
			}
			catch (const std::exception&)
			{
				skipped++;
			}
		}
		return skipped;
	}

	std::vector<uint8_t> Pack(SARC::SarcData& sarc)
	{
		auto packed = SARC::Pack(sarc);
		return ClearpaneYaz0::Compress(packed.data, (int)packed.align);
	}

	// A part's own archive (NxEntry::DoInstall for nxtheme version 9 and later: background, icons, then the layout)
	std::vector<uint8_t> BuildMain(const std::vector<uint8_t>& original, const NxTheme& theme, const std::string& part,
		const std::string& edits, int& leftOut)
	{
		auto unpacked = SARC::Unpack(Yaz0::Decompress(original));
		SwitchThemesCommon::SzsPatcher patcher(unpacked);
		unpacked.files.clear(); // the patcher keeps its own copy
		patcher.CompatFixes = SwitchThemesCommon::LayoutCompatibilityOption::Default;
		if (!patcher.DetectedSarc())
			throw std::runtime_error("this firmware's " + part + " archive isn't one the theme engine knows");

		if (theme.HasMainImage())
		{
			const auto image = theme.GetConvertedMainImage();
			if (std::holds_alternative<std::string>(image))
				throw std::runtime_error(std::get<std::string>(image));
			if (!patcher.PatchMainBG(std::get<FileData>(image)))
				throw std::runtime_error("the background doesn't fit this firmware's layout");
		}

		const auto icons = Patches::textureReplacement::NxNameToList.find(part);
		if (icons != Patches::textureReplacement::NxNameToList.end())
		{
			for (const auto& r : icons->second)
			{
				if (!theme.HasImagePart(r.NxThemeName))
					continue;
				const auto data = theme.GetImagePart(r.NxThemeName, r.W, r.H);
				if (std::holds_alternative<std::string>(data) || !patcher.PatchAppletIcon(std::get<FileData>(data), r.NxThemeName))
					leftOut++;
			}
		}

		if (theme.HasMainLayout())
		{
			if (!patcher.PatchLayouts(Patches::LoadLayout(theme.GetMainLayout()), part))
				throw std::runtime_error("its layout changes couldn't be applied");
			leftOut += patcher.TotalNonCompatibleFixes;
		}

		auto& sarc = patcher.GetFinalSarc();
		leftOut += ApplyEdits(sarc, edits);
		return Pack(sarc);
	}

	// qlaunch's common.szs: the HOME Menu's dialogs, from the home part's common.json
	std::vector<uint8_t> BuildCommon(const std::vector<uint8_t>& original, const NxTheme& theme, const std::string& edits,
		int& leftOut)
	{
		auto unpacked = SARC::Unpack(Yaz0::Decompress(original));
		SwitchThemesCommon::SzsPatcher patcher(unpacked);
		unpacked.files.clear();
		patcher.CompatFixes = SwitchThemesCommon::LayoutCompatibilityOption::Default;
		if (!patcher.PatchLayouts(Patches::LoadLayout(theme.GetCommonLayout()), "common.szs"))
			throw std::runtime_error("its layout changes couldn't be applied");
		leftOut += patcher.TotalNonCompatibleFixes;
		auto& sarc = patcher.GetFinalSarc();
		leftOut += ApplyEdits(sarc, edits);
		return Pack(sarc);
	}

	// What came of one archive, style by style
	struct Outcome
	{
		std::map<std::string, int> LeftOut;       // the styles it was built in: changes that don't fit this firmware
		std::map<std::string, std::string> Error; // the others: why not
	};

	std::string Changes(int n)
	{
		return std::to_string(n) + (n == 1 ? " change" : " changes") + " left out";
	}

	// Names the screen if it was built, and says what's missing: "Settings: 3 changes left out", or with the style where
	// the two differ ("Settings: 3 changes left out in dark, 5 changes left out in light")
	void Report(ClearpaneParts::Result& res, const std::string& name, const Outcome& o)
	{
		if (!o.LeftOut.empty())
			res.Themed.push_back(name);
		std::string line;
		const auto add = [&](const std::string& what) { line += (line.empty() ? "" : ", ") + what; };

		const bool everywhere = o.Error.empty() || o.LeftOut.empty();
		const auto differ = [](const auto& m) {
			return std::any_of(m.begin(), m.end(), [&](const auto& x) { return x.second != m.begin()->second; });
		};
		const bool named = !everywhere || differ(o.LeftOut) || differ(o.Error);
		for (const auto& [style, n] : o.LeftOut)
		{
			if (n && (named || line.empty()))
				add(Changes(n) + (named ? " in " + style : ""));
		}
		for (const auto& [style, why] : o.Error)
		{
			if (named || line.empty())
				add("not installed" + (named ? " in " + style : std::string()) + " (" + why + ")");
		}
		if (!line.empty())
			res.Problems.push_back(name + ": " + line);
	}
}

bool ClearpaneParts::Available()
{
	return fs::Exists(PartsDir + "parts.json");
}

void ClearpaneParts::Font(std::string& file, std::string& sha256)
{
	const json idx = Index();
	file = idx.at("font").at("file").get<std::string>();
	sha256 = idx.at("font").at("sha256").get<std::string>();
}

ClearpaneParts::Result ClearpaneParts::Build(bool lockPatchOk)
{
	DisplayLoading("Loading the theme parts...");
	auto parts = LoadParts();
	Result res;

	std::vector<std::string> titles;
	for (const auto& p : parts)
		if (std::find(titles.begin(), titles.end(), p.Title) == titles.end())
			titles.push_back(p.Title);

	for (const auto& tid : titles)
	{
		const uint64_t id = std::stoull(tid, nullptr, 16);
		const auto hasDialogs = [](const Part& p) {
			return std::any_of(p.Styles.begin(), p.Styles.end(), [](const PartStyle& s) { return s.Files.count("common.json") > 0; });
		};
		std::vector<std::string> paths;
		for (const auto& p : parts)
		{
			if (p.Title != tid || (p.Id == "lock" && !lockPatchOk))
				continue;
			paths.push_back("/lyt/" + p.Archive);
			if (hasDialogs(p))
				paths.push_back("/lyt/common.szs");
		}
		if (paths.empty())
			continue;

		DisplayLoading({ "Reading this firmware's files", tid });
		const auto originals = hactool::ExtractFiles(id, paths);
		const auto original = [&](const std::string& archive) -> const std::vector<uint8_t>& {
			const auto it = originals.find("/lyt/" + archive);
			if (it == originals.end())
				throw std::runtime_error("this firmware has no " + archive);
			return it->second;
		};

		for (auto& p : parts)
		{
			if (p.Title != tid)
				continue;
			if (p.Id == "lock" && !lockPatchOk)
			{
				res.LockSkipped = true;
				continue;
			}
			const bool dialogs = hasDialogs(p); // before the parts' files move into their NxThemes
			Outcome screen, dialog;
			for (auto& s : p.Styles)
			{
				DisplayLoading({ "Building " + p.Name + " (" + s.Style + ")", p.Archive });
				const NxTheme theme(std::move(s.Files));
				try
				{
					if (!theme.IsValid())
						throw std::runtime_error(theme.error.value_or("not a theme part"));
					const auto* target = ThemeTargetInfo::Find(theme.manifest->Target);
					if (!target || target->TitleId != id || target->SzsFile != "/lyt/" + p.Archive)
						throw std::runtime_error("this build's part doesn't match its screen");
					int leftOut = 0;
					auto built = BuildMain(original(p.Archive), theme, p.Id, s.Anims, leftOut);
					res.Styles[s.Style].push_back({ fs::path::RomfsFolder(tid) + "lyt/" + p.Archive, std::move(built) });
					screen.LeftOut[s.Style] = leftOut;
				}
				catch (const std::exception& ex)
				{
					screen.Error[s.Style] = ex.what();
					continue; // its dialogs go with it
				}

				if (!theme.HasCommonLayout())
					continue;
				try
				{
					int leftOut = 0;
					auto built = BuildCommon(original("common.szs"), theme, s.CommonAnims, leftOut);
					res.Styles[s.Style].push_back({ fs::path::RomfsFolder(tid) + "lyt/common.szs", std::move(built) });
					dialog.LeftOut[s.Style] = leftOut;
				}
				catch (const std::exception& ex)
				{
					dialog.Error[s.Style] = ex.what();
				}
			}
			Report(res, p.Name, screen);
			if (dialogs)
				Report(res, p.Name + " dialogs", dialog);
		}
	}

	if (res.Styles.empty())
	{
		std::string why;
		for (const auto& p : res.Problems)
			why += "\n" + p;
		throw std::runtime_error("None of the theme parts could be built on this firmware. Nothing was written." + why);
	}
	return res;
}
