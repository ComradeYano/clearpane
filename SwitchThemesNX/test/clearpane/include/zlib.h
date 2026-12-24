// Added for Clearpane (2026-12-23), for the Linux tests only: zlib's names from the miniz the app already bundles, so the
// tests need no zlib headers on the machine they run on.
#pragma once
#define MINIZ_HEADER_FILE_ONLY
#include "../../../Libs/zip/miniz.h"
