// Added for Clearpane (2026-11-11): stage 3, the app's main page (status, Install, Remove).
#pragma once
#include "../UI/UI.hpp"
#include "../SwitchTools/ClearpaneInstall.hpp"

class ClearpanePage : public IPage
{
public:
	ClearpanePage();

	void Render(int X, int Y) override;
	void Update() override;

private:
	Clearpane::Status status;
	bool hasPatchSet = false;
	bool dirty = true;
};
