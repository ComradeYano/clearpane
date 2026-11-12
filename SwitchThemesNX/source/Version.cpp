// Modified for Clearpane (2026-11-11): UPSTREAM_VER; the user agent names Clearpane after NXThemes. 2026-11-12:
// Version::Number.
#include "Version.hpp"

#ifdef _MSC_VER
	#define VER_NUM "Development"
#endif

#ifndef GITVER
	#define GITVER "Unknown version"
#endif

// The NXThemes Installer release this fork is based on (from the makefile)
#ifndef UPSTREAM_VER
	#define UPSTREAM_VER "unknown"
#endif

// VER_NUM and GITVER come from the makefile
#define VER_NAME "Ver. " VER_NUM

#ifdef DEVBUILD
	const std::string Version::Name = VER_NAME " - DEV BUILD";
#else
	const std::string Version::Name = VER_NAME;
#endif

const std::string Version::Number = VER_NUM;
const std::string Version::Commit = "Commit: " GITVER;
// Services that check for "NXThemes/<version>" keep seeing the release this fork is based on
const std::string Version::UserAgent = "NXThemes/" UPSTREAM_VER " (Clearpane/" VER_NUM ")";
const std::string Version::Upstream = UPSTREAM_VER;