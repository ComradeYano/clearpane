// Added for Clearpane (2026-12-23): power cuts and failing calls for the boot guard's scenario tests. guard.c includes
// this only in the test builds (-DGUARD_TESTS in test/host/Makefile and Makefile.test; the boot module's Makefile
// doesn't define it). Its calls that change the card then go through these wrappers (in guard_tests.c), which count
// them and can make them fail: every one from some step on (the power is gone), or a single one.
#pragma once
#include "guard_fs.h"

uint32_t cut_rename_file(const char* from, const char* to);
uint32_t cut_rename_dir(const char* from, const char* to);
uint32_t cut_delete_file(const char* path);
uint32_t cut_mkdir(const char* path);
uint32_t cut_rmdir(const char* path);
uint32_t cut_rmtree(const char* path);

#ifdef GUARD_CUT_CALLS
#define gfs_rename_file cut_rename_file
#define gfs_rename_dir cut_rename_dir
#define gfs_delete_file cut_delete_file
#define gfs_mkdir cut_mkdir
#define gfs_rmdir cut_rmdir
#define gfs_rmtree cut_rmtree
#define gfs_write no_writes_in_guard_c // a write would need a wrapper too
#endif
