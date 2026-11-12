// Modified for Clearpane (2026-11-11): the boot guard's status for the Settings page.
#pragma once
#include "../SwitchThemesCommon/Patcher.hpp"
#include "../SwitchTools/ClearpaneInstall.hpp"
#include "../UI/UI.hpp"
#include <optional>

namespace Settings {
	extern bool UseIcons;
	extern bool UseCommon;
	extern SwitchThemesCommon::LayoutCompatibilityOption HomeMenuCompat;
};

class SettingsPage : public IPage
{
	public:
		SettingsPage();	
		
		void Render(int X, int Y) override;
		void Update() override;

		static void ReloadSysmoduleInfo();
		static bool InstallSysmodule();
		static bool RemoveSysmodule(bool dialogs);
	private:
		static std::optional<int> sysmoduleInstalled;
		static std::optional<int> bundledSysmodule;

		void UISysmoduleAlreadyInstalled();
		void UISysmoduleBuildMissing();
		void UISysmoduleUpdateAvailable();
		void UISysmoduleNotInstalled();

		void UISetupFirstItem();
		u32 firstUiItem;
		bool focusItemPreventsLeft;

		Clearpane::GuardModule guard = Clearpane::GuardModule::Missing;
		bool guardDirty = true;
};
