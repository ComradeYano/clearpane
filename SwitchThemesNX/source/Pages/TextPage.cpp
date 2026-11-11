#include "TextPage.hpp"
#include "../Version.hpp"
#include "../ViewFunctions.hpp"
#include "../SwitchThemesCommon/Common.hpp"

using namespace std;

TextPage::TextPage(const std::string& title, const std::string& text) :
	Text(text)
{
	Name = title;
	c_str = Text.c_str();
}

TextPage::TextPage(const char* title, const char* text) 
{
	Name = title;
	c_str = text;
}

void TextPage::Render(int X, int Y)
{
	Utils::ImGuiSetupPage(this, X, Y);
	ImGui::PushFont(font25);
	ImGui::TextWrapped(c_str);
	ImGui::PopFont();
	Utils::ImGuiSetWindowScrollable();
	Utils::ImGuiCloseWin();
}

void TextPage::Update()
{
	Parent->PageLeaveFocus(this);
}

// Modified for Clearpane (2026-11-11): credits name the fork and the release it's based on.
CreditsPage::CreditsPage() :
	creditsText("Clearpane " + Version::Name + " - Core Ver." + SwitchThemesCommon::CoreVer +
		'\n' + Version::Commit +
		"\nBased on NXThemes Installer " + Version::Upstream + " by exelix (GPL-2.0)" +
		"\nSource: github.com/exelix11/SwitchThemeInjector"+
		"\nDonations: ko-fi.com/exelix11\n\n")
{
	Name = "Credits";
}

void CreditsPage::Render(int X, int Y)
{
	Utils::ImGuiSetupPage(this, X, Y);
	ImGui::SetCursorPosY(20);
	ImGui::PushFont(font30);
	ImGui::TextWrapped(creditsText.c_str());
	ImGui::PopFont();

	ImGui::PushFont(font25);
	ImGui::TextWrapped(
		"Thanks to:\n"
		"Migush for themezer\n"
		"Syroot for BinaryData lib\n"
		"AboodXD for Bntx editor and sarc lib\n"
		"shchmue for Lockpick\n"
		"SciresM for hactool\n"
		"Everyone from Atmosphere and libnx\n"
		"switch-stuff on github for the font converter\n"
		"Fincs for the hybrid_app template\n"
		"Everyone from the DearImgui github repo"
	);

	ImGui::PopFont();
	Utils::ImGuiSetWindowScrollable();
	Utils::ImGuiCloseWin();
}

void CreditsPage::Update()
{
	if (Utils::PageLeaveFocusInput())
		Parent->PageLeaveFocus(this);
}

