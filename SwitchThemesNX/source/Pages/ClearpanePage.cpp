// Added for Clearpane (2026-11-11): stage 3, the app's main page. Shows whether the theme is installed (from the
// record Install writes) and offers Install and Remove; the work is in SwitchTools/ClearpaneInstall.cpp.
#include "ClearpanePage.hpp"
#include "../ViewFunctions.hpp"

#include <exception>
#include <string>

ClearpanePage::ClearpanePage()
{
	Name = "Clearpane";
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

	Utils::ImGuiSetupPage(this, X, Y);
	ImGui::PushFont(font30);
	ImGui::TextWrapped("Clearpane themes the HOME Menu, Settings, the User page, Player Select, the system apps, the keyboard and the system font.");
	ImGui::NewLine();

	std::string line;
	ImVec4 colour = { 0.75f, 0.75f, 0.75f, 1.0f };
	if (!status.Installed)
		line = "Not installed.";
	else if (!status.Complete)
	{
		line = "An install didn't finish. Install again, or remove it.";
		colour = Colors::Red;
	}
	else if (status.Firmware != firmware)
	{
		line = "Installed for firmware " + status.Firmware + ", but this console runs " + firmware + ". Remove it, or install again if this build supports " + firmware + ".";
		colour = Colors::Red;
	}
	else
	{
		line = "Installed for firmware " + firmware + " (" + std::to_string(status.Files) + " files).";
		colour = Colors::Highlight;
	}
	ImGui::PushStyleColor(ImGuiCol_Text, colour);
	ImGui::TextWrapped("%s", line.c_str());
	ImGui::PopStyleColor();

	if (!hasPatchSet)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Colors::Red);
		ImGui::TextWrapped("This build has no patch set for firmware %s, so it can't install here yet.", firmware.c_str());
		ImGui::PopStyleColor();
	}
	ImGui::NewLine();

	if (hasPatchSet && ImGui::Button(status.Installed ? "Install again" : "Install"))
	{
		PushFunction([this]()
		{
			if (!YesNoPage::Ask(
				"Install Clearpane?\n\n"
				"It replaces any theme installed for the HOME Menu, the User page and Player Select, and the system font. "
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
				"This deletes every file it installed. Restart the console afterwards."))
				return;
			try
			{
				const std::string msg = Clearpane::Remove();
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
