// Added for Clearpane (2026-11-11): guard_fs.h on libnx's raw file-system calls (no fsdev, no heap).
#pragma once
#include <switch.h>

// Every path is put under root ("" for the SD card itself; the test app uses its own folder)
void gfs_nx_init(FsFileSystem* fs, const char* root);
