// Added for Clearpane (2026-11-11): stage 2's read-only check. For every program the firmware's patch set changes, it
// reads Nintendo's original files from this console's system storage (the reader "Extract home menu" uses) and the
// program's build ID, and compares them with the sizes and SHA-256 hashes made on the PC
// (romfs:/clearpane/<firmware>.json, written by scripts/patchset.py in the theme project). Nothing is written.
#include "ClearpaneCheckPage.hpp"
#include "../ViewFunctions.hpp"
#include "../SwitchTools/hactool.hpp"
#include "../SwitchThemesCommon/Common.hpp"
#include "../SwitchThemesCommon/json.hpp"
#include "../Platform/PlatformFs.hpp"
#include "../fs.hpp"

#include <cctype>
#include <cstdint>
#include <exception>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#else
#include <mbedtls/sha256.h>
#endif

using json = nlohmann::json;

namespace
{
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
			c = (char)std::tolower((unsigned char)c);
		return s;
	}

	std::string FirmwareString()
	{
		return std::to_string(hos::Version.major) + "." + std::to_string(hos::Version.minor) + "." +
			std::to_string(hos::Version.micro);
	}
}

ClearpaneCheckPage::ClearpaneCheckPage()
{
	Name = "Check system files";
}

void ClearpaneCheckPage::RunCheck()
{
	Results.clear();
	AllOk = false;
	HasRun = true;

	const std::string firmware = FirmwareString();
	const std::string setPath = std::string(ASSET("clearpane/")) + firmware + ".json";
	if (!fs::Exists(setPath))
	{
		Summary = "This build has no patch set for firmware " + firmware + " (only 21.0.0).";
		return;
	}

	const auto raw = fs::OpenFile(setPath);
	const json set = json::parse(std::string(raw.begin(), raw.end()));

	size_t filesOk = 0, filesTotal = 0, buildsOk = 0, buildsTotal = 0;
	for (const auto& t : set.at("titles"))
	{
		TitleResult r;
		r.Title = t.at("title").get<std::string>();
		r.Name = t.at("name").get<std::string>();
		const uint64_t tid = std::stoull(r.Title, nullptr, 16);
		DisplayLoading({ "Checking " + r.Name, r.Title });

		// The program's build ID (what the fade patches are made for): 20 bytes, then zeros up to 32
		buildsTotal++;
		try
		{
			const auto got = Lower(hactool::BuildIDToString(hactool::GetTitleBuildID(tid)));
			auto want = Lower(t.at("build_id").get<std::string>());
			if (want.size() < got.size())
				want.append(got.size() - want.size(), '0');
			r.BuildOk = got == want;
			r.BuildDetail = r.BuildOk ? "build ID matches" : "build ID " + got.substr(0, 12) + "..., expected " + want.substr(0, 12) + "...";
		}
		catch (const std::exception& ex)
		{
			r.BuildDetail = std::string("build ID not read: ") + ex.what();
		}
		if (r.BuildOk)
			buildsOk++;

		// The original files, all in one pass; if one is missing, read the others one by one
		std::vector<std::string> paths;
		for (const auto& f : t.at("files"))
			paths.push_back(f.at("path").get<std::string>());

		std::unordered_map<std::string, std::vector<uint8_t>> files;
		bool readAll = true;
		try
		{
			files = hactool::ExtractFiles(tid, paths);
		}
		catch (const std::exception&)
		{
			readAll = false;
		}
		if (!readAll)
		{
			for (const auto& p : paths)
			{
				try
				{
					auto one = hactool::ExtractFiles(tid, { p });
					for (auto& kv : one)
						files[kv.first] = std::move(kv.second);
				}
				catch (const std::exception&)
				{
				}
			}
		}

		for (const auto& f : t.at("files"))
		{
			FileResult fr;
			fr.Path = f.at("path").get<std::string>();
			filesTotal++;
			auto it = files.find(fr.Path);
			if (it == files.end())
			{
				fr.Detail = "not found";
			}
			else
			{
				const uint64_t size = it->second.size();
				const std::string hash = Sha256Hex(it->second);
				fr.Ok = size == f.at("size").get<uint64_t>() && hash == Lower(f.at("sha256").get<std::string>());
				fr.Detail = fr.Ok ? "matches" : "differs (" + std::to_string(size) + " bytes, sha256 " + hash.substr(0, 12) + "...)";
				std::vector<uint8_t>().swap(it->second);
			}
			if (fr.Ok)
				filesOk++;
			r.Files.push_back(fr);
		}
		Results.push_back(std::move(r));
	}

	AllOk = filesOk == filesTotal && buildsOk == buildsTotal && filesTotal > 0;
	Summary = "Firmware " + firmware + ": " + std::to_string(filesOk) + " of " + std::to_string(filesTotal) +
		" original files and " + std::to_string(buildsOk) + " of " + std::to_string(buildsTotal) + " programs match. " +
		(AllOk ? "Clearpane can install everything on this console." : "Clearpane could only install the theme parts and the font here.");
}

void ClearpaneCheckPage::Render(int X, int Y)
{
	Utils::ImGuiSetupPage(this, X, Y);
	ImGui::PushFont(font30);
	ImGui::TextWrapped("Reads the original files Clearpane will change from this console's system storage and compares them with its patch set. Nothing is written.");

	if (ImGui::Button(HasRun ? "Check again" : "Run the check"))
	{
		PushFunction([this]()
		{
			try
			{
				RunCheck();
			}
			catch (const std::exception& ex)
			{
				HasRun = true;
				AllOk = false;
				Summary = std::string("The check failed: ") + ex.what();
			}
		});
	}
	PAGE_RESET_FOCUS;
	ImGui::PopFont();

	if (HasRun)
	{
		ImGui::PushFont(font25);
		ImGui::PushStyleColor(ImGuiCol_Text, AllOk ? Colors::Highlight : Colors::Red);
		ImGui::TextWrapped("%s", Summary.c_str());
		ImGui::PopStyleColor();

		int line = 0;
		for (const auto& r : Results)
		{
			size_t ok = 0;
			for (const auto& f : r.Files)
				if (f.Ok)
					ok++;
			const bool all = r.BuildOk && ok == r.Files.size();

			// Selectable rows, so the D-pad can scroll through the list
			const std::string label = std::string(all ? "OK   " : "!!   ") + r.Name + ": " + std::to_string(ok) + " of " +
				std::to_string(r.Files.size()) + " files, " + r.BuildDetail + "##row" + std::to_string(line++);
			ImGui::PushStyleColor(ImGuiCol_Text, all ? Colors::Highlight : Colors::Red);
			ImGui::Selectable(label.c_str());
			ImGui::PopStyleColor();

			if (!all)
			{
				for (const auto& f : r.Files)
				{
					if (f.Ok)
						continue;
					const std::string sub = "      " + f.Path + ": " + f.Detail + "##row" + std::to_string(line++);
					ImGui::PushStyleColor(ImGuiCol_Text, Colors::Red);
					ImGui::Selectable(sub.c_str());
					ImGui::PopStyleColor();
				}
			}
		}
		ImGui::PopFont();
	}

	Utils::ImGuiCloseWin();
}

void ClearpaneCheckPage::Update()
{
	if (Utils::PageLeaveFocusInput())
		Parent->PageLeaveFocus(this);
}
