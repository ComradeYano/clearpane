// Modified for Clearpane (2026-11-11): Version::Upstream. 2026-11-12: Version::Number.
#pragma once
#include <string>

namespace Version {
	extern const std::string Name;
	// Clearpane's version number alone, e.g. "0.5.0" (the install record names the version that wrote it)
	extern const std::string Number;
	extern const std::string Commit;
	extern const std::string UserAgent;
	// The NXThemes Installer release this fork is based on
	extern const std::string Upstream;
}