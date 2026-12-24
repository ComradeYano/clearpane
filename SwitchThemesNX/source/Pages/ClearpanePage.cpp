// Added for Clearpane (2026-11-11): stage 3, the app's main page. Shows whether the theme is installed (from the
// record Install writes) and offers Install and Remove; the work is in SwitchTools/ClearpaneInstall.cpp.
// Stage 4 (2026-11-11): the boot guard's state, and Remove asks before deleting files that changed since install.
// Stage 5 (2026-11-12): on firmware without a patch set it offers the parts only, and shows what it built and left out
// before writing; when the full set doesn't fit this console it offers the parts instead. The status comes from the
// boot guard's files, so installs for two firmwares (emuMMC and sysMMC, or before and after an update) read right.
// Removed files that changed are named, since nothing records them afterwards.
// 1.0.0 (2026-11-12): a line (and a sentence in the Install question) when NXThemes Installer's lock-screen patch for
// this HOME Menu isn't on the SD card, since Install then leaves the lock screen as it is.
// 1.1.0 (2026-12-23): two styles. A line says which one is in place, that it follows System Settings > Themes, and when a
// restart would change it; the setting is read again while the page is open, since it can change in the background.
#include "ClearpanePage.hpp"
#include "../ViewFunctions.hpp"
#include "../SwitchTools/ClearpaneRecord.hpp"

#include <algorithm>
#include <exception>
#include <string>

namespace
{
	const char* PartsCover =
		"the HOME Menu and its dialogs, the lock screen, All Software, Settings, News, the User page, Player Select and "
		"the system font. Controllers, the Album, the keyboard, Quick Settings, the POWER menu, pop-ups, the options "
		"menu and the other system screens stay stock, and screen changes may flash grey.";

	const char* Replaces =
		"It installs two styles, dark and light, and follows System Settings > Themes at every restart. It replaces any "
		"theme installed for the HOME Menu, the User page and Player Select, and the system font. Its boot guard takes the "
		"place of NXThemes Installer's update-detection module.";

	const char* LockPatchNote =
		"The lock screen needs NXThemes Installer's HOME Menu patch for this firmware, and it isn't on the SD card yet. "
		"Clearpane downloads it when it starts if the Switch is online: close Clearpane and open it again, or use the "
		"\"Themes patches\" page if it's shown. Installing without it leaves the lock screen as it is.";

	void Line(const std::string& text, const ImVec4& colour)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, colour);
		ImGui::TextWrapped("%s", text.c_str());
		ImGui::PopStyleColor();
	}

	std::string Lines(const std::vector<std::string>& items)
	{
		std::string s;
		for (size_t i = 0; i < items.size() && i < 6; i++)
			s += "\n" + items[i];
		if (items.size() > 6)
			s += "\n(and " + std::to_string(items.size() - 6) + " more)";
		return s;
	}

	std::string Join(const std::vector<std::string>& items)
	{
		std::string s;
		for (size_t i = 0; i < items.size(); i++)
			s += (i == 0 ? "" : i + 1 == items.size() ? " and " : ", ") + items[i];
		return s;
	}

	// The record's install for the running firmware: the same version hash, or the same firmware for an old record
	const Clearpane::InstallInfo* InstallFor(const Clearpane::Status& s)
	{
		const std::string hash = ClearpaneRecord::Lower(s.Running.Hash);
		for (const auto& i : s.Installs)
			if ((!i.Hash.empty() && i.Hash == hash) || (i.Hash.empty() && i.Firmware == s.Running.Firmware))
				return &i;
		return nullptr;
	}

	std::string KindText(const Clearpane::InstallInfo& i)
	{
		return i.Kind == "parts" ? "parts only" : "the full theme";
	}

	// The style in place, and what a restart would make of it. finished: the install wasn't cut off.
	void StyleLine(const Clearpane::Status& s, bool finished, const ImVec4& colour)
	{
		const std::string other = s.ListStyle == "light" ? "dark" : "light";
		const bool both = std::find(s.StoredStyles.begin(), s.StoredStyles.end(), other) != s.StoredStyles.end();
		if (!both && finished)
			Line("Style: " + s.ListStyle + " only. Install again to add the " + other + " style; Clearpane then follows System "
				"Settings > Themes.", colour);
		else if (!both || s.Guard != Clearpane::GuardModule::On || s.SystemStyle.empty())
			Line("Style: " + s.ListStyle + ".", colour);
		else if (s.SystemStyle == s.ListStyle)
			Line("Style: " + s.ListStyle + ", following System Settings > Themes (" + Clearpane::SettingName(s.SystemStyle) + ").",
				colour);
		else
			Line("Style: " + s.ListStyle + ". System Settings > Themes is on " + Clearpane::SettingName(s.SystemStyle) + " now: "
				"restart the console to switch to " + s.SystemStyle + ".", Colors::Highlight);
	}
}

ClearpanePage::ClearpanePage()
{
	Name = "Clearpane";
}

void ClearpanePage::Render(int X, int Y)
{
	// About once a second: the user may have changed the setting while Clearpane was in the background
	if (++frames >= 60)
	{
		frames = 0;
		dirty |= Clearpane::SystemStyle() != status.SystemStyle;
	}
	if (dirty)
	{
		status = Clearpane::ReadStatus();
		offerReason.clear();
		offer = Clearpane::Offer(offerReason);
		dirty = false;
	}
	const std::string& firmware = status.Running.Firmware;
	const ImVec4 grey = { 0.75f, 0.75f, 0.75f, 1.0f };

	Utils::ImGuiSetupPage(this, X, Y);
	ImGui::PushFont(font30);
	ImGui::TextWrapped("Clearpane themes the HOME Menu, Settings, the User page, Player Select, the system apps, the keyboard and the system font, in dark or light.");
	ImGui::NewLine();

	const Clearpane::InstallInfo* here = InstallFor(status);
	if (!status.Installed)
		Line("Not installed.", grey);
	else if (!status.RecordError.empty())
		Line("Clearpane's install record (SD:/config/clearpane/installed.json) can't be read: " + status.RecordError, Colors::Red);
	else if (status.ListActive && status.ListMatches)
	{
		if (here && !here->Complete)
			Line("An install didn't finish. Install again, or remove it.", Colors::Red);
		else if (here)
			Line("On: " + KindText(*here) + " for firmware " + firmware + " (" + std::to_string(here->Files) + " files).", Colors::Highlight);
		else
			Line("On for firmware " + firmware + ".", Colors::Highlight);
		StyleLine(status, !here || here->Complete, grey);
	}
	else if (status.ListActive)
	{
		// The guard deals with these at the next start; without it, installing puts them aside too
		const std::string what = status.ListDamaged ? "The boot guard's list of the theme's files is damaged. " :
			"The theme's files in place were made for firmware " + status.ListFirmware + ", and this console runs " + firmware + ". ";
		if (status.Guard == Clearpane::GuardModule::On)
			Line(what + "Restart the console so the boot guard can switch them off.", Colors::Red);
		else
			Line(what + "The boot guard isn't running to switch them off: " +
				(offer != Clearpane::Kind::None ? "install for this firmware, or remove Clearpane." : "remove Clearpane."), Colors::Red);
	}
	else if (!status.StoredStyles.empty())
		Line("Switched off: the boot guard moved the theme's files aside. Restart the console to switch it back on.", Colors::Red);
	else if (!status.Stored.empty())
		Line("Switched off: installed for " + Join(status.Stored) + ", and this console runs " + firmware + ". The boot "
			"guard keeps those files aside until that firmware runs again.", Colors::Red);
	else
		Line("The theme's files aren't in place for firmware " + firmware + ". Install again, or remove it.", Colors::Red);

	if (status.TestSwitch)
		Line("Test switch on (SD:/config/clearpane/guard-test-mismatch): Clearpane and the boot guard treat this console "
			"as firmware \"test\", which has no full set.", Colors::Red);

	if (status.Installed)
	{
		switch (status.Guard)
		{
		case Clearpane::GuardModule::On:
			Line("Boot guard: on." + (status.LastBoot.empty() ? std::string() : " Last restart: " + status.LastBoot + "."), grey);
			break;
		case Clearpane::GuardModule::Off:
			Line("Boot guard: switched off (its boot2.flag is missing), so a firmware update could stop the console from "
				"starting. Install again to switch it on.", Colors::Red);
			break;
		case Clearpane::GuardModule::Other:
			Line("Boot guard: replaced by NXThemes Installer's own module, which only protects the HOME Menu. Install again "
				"to put Clearpane's back.", Colors::Red);
			break;
		default:
			Line("Boot guard: not installed. Install again to add it.", Colors::Red);
			break;
		}
		if ((status.ListActive || !status.StoredStyles.empty()) && !status.Stored.empty())
			Line("Also installed for: " + Join(status.Stored) + " (kept aside while this firmware runs).", grey);
	}

	if (offer == Clearpane::Kind::Parts && !here)
		Line("This version supports firmware " + firmware + " with parts only: " + PartsCover, grey);
	else if (offer == Clearpane::Kind::None)
		Line(offerReason, Colors::Red);
	if (offer != Clearpane::Kind::None && status.LockPatchMissing)
		Line(LockPatchNote, Colors::Red);
	ImGui::NewLine();

	if (offer != Clearpane::Kind::None)
	{
		std::string label;
		if (offer == Clearpane::Kind::Full)
			label = here ? "Install again" : status.Installed ? "Install for " + firmware : "Install";
		else
			label = here ? "Install parts only again" : "Install parts only";
		if (ImGui::Button(label.c_str()))
		{
			const auto kind = offer;
			PushFunction([this, kind]() { RunInstall(kind); });
		}
	}
	PAGE_RESET_FOCUS;

	if (status.Installed && ImGui::Button("Remove"))
		PushFunction([this]() { RunRemove(); });

	ImGui::PopFont();
	Utils::ImGuiSetWindowScrollable(); // with every line there is, it's longer than the page
	Utils::ImGuiCloseWin();
}

void ClearpanePage::RunInstall(Clearpane::Kind kind)
{
	const std::string firmware = status.Running.Firmware;
	const std::string lock = status.LockPatchMissing ?
		"\n\nThe lock screen's HOME Menu patch isn't on the SD card, so the lock screen will stay as it is." : "";
	if (kind == Clearpane::Kind::Full)
	{
		if (!YesNoPage::Ask(std::string("Install Clearpane?\n\n") + Replaces + " Restart the console afterwards." + lock))
			return;
	}
	else if (!YesNoPage::Ask("Install Clearpane's parts for firmware " + firmware + "?\n\nThat's " + PartsCover + "\n\n" +
		Replaces + " Clearpane builds the parts first and shows what fits before anything is written." + lock))
		return;

	try
	{
		Clearpane::Prepared p;
		try
		{
			p = Clearpane::Prepare(kind);
		}
		catch (const Clearpane::MismatchError& ex)
		{
			dirty = true;
			if (!YesNoPage::Ask(std::string("The full set can't be used on this console: ") + ex.what() +
				" Nothing was written.\n\nInstall the parts only instead? That's " + PartsCover, "Parts only", "Cancel"))
				return;
			p = Clearpane::Prepare(Clearpane::Kind::Parts);
		}

		if (p.Type == Clearpane::Kind::Parts)
		{
			std::string summary = "Ready to write " + std::to_string(p.FileCount()) + " files: " + Join(p.Themed) +
				(p.Styles.size() > 1 ? ", in both styles, the" : ", in the " + p.Active + " style only, the") +
				" system font and the boot guard.";
			if (!p.Problems.empty())
				summary += "\n\nLeft out because they don't fit firmware " + p.Id.Firmware + ":" + Lines(p.Problems);
			for (const auto& n : p.Notes)
				summary += "\n\n" + n;
			if (!YesNoPage::Ask(summary + "\n\nWrite them now?", "Write them", "Cancel"))
			{
				dirty = true;
				return;
			}
		}

		const std::string msg = Clearpane::Write(p);
		dirty = true;
		// Restart soon: the running HOME Menu and overlay still hold the old files' sizes for screens they haven't
		// opened yet
		if (YesNoPage::Ask(msg + "\n\nRestart now?", "Restart now", "Later"))
			PlatformReboot();
	}
	catch (const std::exception& ex)
	{
		dirty = true;
		DialogBlocking(std::string("Install failed: ") + ex.what());
	}
}

void ClearpanePage::RunRemove()
{
	if (!YesNoPage::Ask(
		"Remove Clearpane?\n\n"
		"This deletes every file it installed, for every firmware, its boot guard and the files the guard keeps aside. "
		"Restart the console afterwards."))
		return;
	try
	{
		bool deleteChanged = true;
		const auto changed = Clearpane::ChangedFiles();
		if (!changed.empty())
			deleteChanged = YesNoPage::Ask(
				std::to_string(changed.size()) + (changed.size() == 1 ? " installed file has" : " installed files have") +
				" changed since Clearpane wrote " + (changed.size() == 1 ? "it" : "them") + "; another theme or tool may "
				"have replaced " + (changed.size() == 1 ? "it" : "them") + ":" + Lines(changed) + "\n\nDelete " +
				(changed.size() == 1 ? "it" : "them") + " too?",
				changed.size() == 1 ? "Delete it" : "Delete them", changed.size() == 1 ? "Keep it" : "Keep them");
		const std::string msg = Clearpane::Remove(deleteChanged);
		dirty = true;
		if (YesNoPage::Ask(msg + "\n\nRestart now?", "Restart now", "Later"))
			PlatformReboot();
	}
	catch (const std::exception& ex)
	{
		dirty = true;
		DialogBlocking(std::string("Remove failed: ") + ex.what());
	}
}

void ClearpanePage::Update()
{
	if (Utils::PageLeaveFocusInput())
		Parent->PageLeaveFocus(this);
}
