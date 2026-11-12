// Added for Clearpane (2026-11-11): the few file operations the boot guard needs (guard.c), so the same logic runs
// in the boot module and the on-console test app (guard_fs_nx.c, libnx's raw file-system calls) and in the CI's
// Linux tests (test/host/guard_fs_posix.c). Paths are absolute SD card paths ("/atmosphere/..."); each layer can put
// them under a root folder. Renames never replace an existing file, as on the console.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// gfs_type results
#define GFS_MISSING 0
#define GFS_FILE 1
#define GFS_DIR 2
#define GFS_ERROR 3

// Error codes of our own (a console result code never reaches 0x400000)
#define GFS_TOO_BIG 0x01000001u   // gfs_read: the file is larger than the buffer (which holds its start)
#define GFS_TOO_LONG 0x01000002u  // the path doesn't fit
#define GFS_SHORT 0x01000003u     // gfs_read: fewer bytes than the file's size
#define GFS_EXISTS 0x01000004u    // a rename's destination exists
#define GFS_NOT_DIR 0x01000005u   // the path exists but isn't a folder
#define GFS_STOP 0xFFFFFFFFu      // gfs_list callback: stop listing (not an error)

#define GFS_PATH_MAX 0x301

// The folder every path is put under ("" for the SD card itself)
const char* gfs_root(void);
int gfs_type(const char* path);
// Reads up to cap bytes from the start of a file; *len is how many were read
uint32_t gfs_read(const char* path, void* buf, size_t cap, size_t* len);
// Creates or replaces a file (its folder must exist)
uint32_t gfs_write(const char* path, const void* data, size_t len);
uint32_t gfs_rename_file(const char* from, const char* to);
uint32_t gfs_rename_dir(const char* from, const char* to);
uint32_t gfs_delete_file(const char* path);
// Creates a folder; 0 if it was already one
uint32_t gfs_mkdir(const char* path);
// Deletes a folder only if it's empty
uint32_t gfs_rmdir(const char* path);
// Deletes a folder and everything in it
uint32_t gfs_rmtree(const char* path);
uint32_t gfs_mtime(const char* path, uint64_t* modified, bool* valid);
// Calls cb for each entry of a folder (folders, files or both); stops at the callback's first nonzero answer and
// returns it, except GFS_STOP, which ends the listing with 0
typedef uint32_t (*gfs_list_cb)(const char* dir, const char* name, bool is_dir, void* ctx);
uint32_t gfs_list(const char* dir, bool dirs, bool files, gfs_list_cb cb, void* ctx);
