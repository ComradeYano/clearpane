// Added for Clearpane (2026-11-11): stage 3, the app's main page. Shows whether the theme is installed (from the
// record Install writes) and offers Install and Remove; the work is in SwitchTools/ClearpaneInstall.cpp.
// Stage 4 (2026-11-11): the boot guard's state, and Remove asks before deleting files that changed since install.
#include "ClearpanePage.hpp"
#include "../ViewFunctions.hpp"

#include <exception>
#include <string>

ClearpanePage::ClearpanePage()
{
	Name = "Clearpane";
}

static void Line(const std::string& text, const ImVec4& colour)
{
	ImGui::PushStyleColor(ImGuiCol_Text, colour);
	ImGui::TextWrapped("%s", text.c_str());
	ImGui::PopStyleColor();
}

void ClearpanePage::Render(int X, int Y)
{
	if (dirty)
	{
		status = Clearpane::ReadStatus();
		hasPatchSet = Clearpane::HasPatchSet();
		dirty = false;
	}
	const std::string firmware = Clearpane::RunningFirmware();
	const ImVec4 grey = { 0.75f, 0.75f, 0.75f, 1.0f };

	Utils::ImGuiSetupPage(this, X, Y);
	ImGui::PushFont(font30);
	ImGui::TextWrapped("Clearpane themes the HOME Menu, Settings, the User page, Player Select, the system apps, the keyboard and the system font.");
	ImGui::NewLine();

	if (!status.Installed)
		Line("Not installed.", grey);
	else if (!status.Complete)
		Line("An install didn't finish. Install again, or remove it.", Colors::Red);
	else if (status.Firmware != firmware)
		Line("Switched off: Clearpane was installed for firmware " + status.Firmware + " and this console runs " + firmware +
			". The boot guard keeps its files aside until " + status.Firmware + " runs again. Install again if this build "
			"supports " + firmware + ", or remove it.", Colors::Red);
	else if (status.TestSwitch)
		Line("Switched off by the boot guard's test switch (SD:/config/clearpane/guard-test-mismatch): the theme is moved "
			"aside at every restart until that file is deleted.", Colors::Red);
	else if (!status.ListActive && !status.Stored.empty())
		Line("Switched off: the boot guard moved the theme's files aside. Restart the console to switch it back on.", Colors::Red);
	else
		Line("Installed for firmware " + firmware + " (" + std::to_string(status.Files) + " files).", Colors::Highlight);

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
		std::string others;
		for (const auto& s : status.Stored)
			if (s != firmware)
				others += (others.empty() ? "" : ", ") + s;
		if (!others.empty())
			Line("Stored for other firmware: " + others + ".", grey);
	}

	if (!hasPatchSet)
		Line("This build has no patch set for firmware " + firmware + ", so it can't install here yet.", Colors::Red);
	ImGui::NewLine();

	if (hasPatchSet && ImGui::Button(status.Installed ? "Install again" : "Install"))
	{
		PushFunction([this]()
		{
			if (!YesNoPage::Ask(
				"Install Clearpane?\n\n"
				"It replaces any theme installed for the HOME Menu, the User page and Player Select, and the system font. "
				"Its boot guard takes the place of NXThemes Installer's update-detection module. "
				"Restart the console afterwards."))
				return;
			try
			{
				const std::string msg = Clearpane::Install();
				dirty = true;
				// Restart soon: the running HOME Menu and overlay still hold the old files' sizes for screens they
				// haven't opened yet
				if (YesNoPage::Ask(msg + "\n\nRestart now?", "Restart now", "Later"))
					PlatformReboot();
			}
			catch (const std::exception& ex)
			{
				dirty = true;
				DialogBlocking(std::string("Install failed: ") + ex.what());
			}
		});
	}
	PAGE_RESET_FOCUS;

	if (status.Installed && ImGui::Button("Remove"))
	{
		PushFunction([this]()
		{
			if (!YesNoPage::Ask(
				"Remove Clearpane?\n\n"
				"This deletes every file it installed, its boot guard and the files the guard keeps aside for other "
				"firmware. Restart the console afterwards."))
				return;
			try
			{
				bool deleteChanged = true;
				const auto changed = Clearpane::ChangedFiles();
				if (!changed.empty())
				{
					std::string list;
					for (size_t i = 0; i < changed.size() && i < 4; i++)
						list += "\n" + changed[i];
					if (changed.size() > 4)
						list += "\n(and " + std::to_string(changed.size() - 4) + " more)";
					deleteChanged = YesNoPage::Ask(
						std::to_string(changed.size()) + " installed files changed since Clearpane wrote them; another "
						"theme or tool may have replaced them:" + list + "\n\nDelete them too?",
						"Delete them", "Keep them");
				}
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
		});
	}

	ImGui::PopFont();
	Utils::ImGuiCloseWin();
}

void ClearpanePage::Update()
{
	if (Utils::PageLeaveFocusInput())
		Parent->PageLeaveFocus(this);
}
