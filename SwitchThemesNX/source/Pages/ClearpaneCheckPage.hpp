// Added for Clearpane (2026-11-11): stage 2, a read-only check of the console's original files (see the .cpp).
#pragma once
#include "../UI/UI.hpp"
#include <string>
#include <vector>

class ClearpaneCheckPage : public IPage
{
public:
	ClearpaneCheckPage();

	void Render(int X, int Y) override;
	void Update() override;

private:
	struct FileResult
	{
		std::string Path;
		std::string Detail;
		bool Ok = false;
	};

	struct TitleResult
	{
		std::string Title;
		std::string Name;
		std::string BuildDetail;
		bool BuildOk = false;
		std::vector<FileResult> Files;
	};

	void RunCheck();

	std::vector<TitleResult> Results;
	std::string Summary;
	bool AllOk = false;
	bool HasRun = false;
};
