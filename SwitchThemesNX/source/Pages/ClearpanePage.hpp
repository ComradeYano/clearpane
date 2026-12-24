// Added for Clearpane (2026-11-11): stage 3, the app's main page (status, Install, Remove).
// Stage 5 (2026-11-12): parts only on firmware without a patch set, and installs for more than one firmware.
// 1.1.0 (2026-12-23): the style in place, and the system setting it follows.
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
	Clearpane::Kind offer = Clearpane::Kind::None;
	std::string offerReason;
	bool dirty = true;
	int frames = 0; // since the system setting was last read

	void RunInstall(Clearpane::Kind kind);
	void RunRemove();
};
