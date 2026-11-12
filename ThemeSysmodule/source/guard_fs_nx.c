// Added for Clearpane (2026-11-11): guard_fs.h on libnx's raw file-system calls (no fsdev, no heap), for the boot
// module and the on-console test app.
#include "guard_fs_nx.h"
#include "guard_fs.h"

#include <string.h>

#define FS_MODULE 2
#define FS_PATH_NOT_FOUND 1

static FsFileSystem* g_fs;
static char g_root[64];

void gfs_nx_init(FsFileSystem* fs, const char* root)
{
	size_t n = strlen(root);
	if (n >= sizeof(g_root))
		n = 0;
	memcpy(g_root, root, n);
	g_root[n] = 0;
	g_fs = fs;
}

const char* gfs_root(void)
{
	return g_root;
}

// root + path, without a trailing slash
static bool full(const char* path, char out[FS_MAX_PATH])
{
	const size_t r = strlen(g_root), p = strlen(path);
	if (r + p + 1 > FS_MAX_PATH)
		return false;
	memcpy(out, g_root, r);
	memcpy(out + r, path, p + 1);
	if (r + p > 1 && out[r + p - 1] == '/')
		out[r + p - 1] = 0;
	return true;
}

int gfs_type(const char* path)
{
	char p[FS_MAX_PATH];
	FsDirEntryType t;
	if (!full(path, p))
		return GFS_ERROR;
	const Result rc = fsFsGetEntryType(g_fs, p, &t);
	if (R_SUCCEEDED(rc))
		return t == FsDirEntryType_Dir ? GFS_DIR : GFS_FILE;
	return (R_MODULE(rc) == FS_MODULE && R_DESCRIPTION(rc) == FS_PATH_NOT_FOUND) ? GFS_MISSING : GFS_ERROR;
}

uint32_t gfs_read(const char* path, void* buf, size_t cap, size_t* len)
{
	char p[FS_MAX_PATH];
	FsFile f;
	s64 size = 0;
	*len = 0;
	if (!full(path, p))
		return GFS_TOO_LONG;
	Result rc = fsFsOpenFile(g_fs, p, FsOpenMode_Read, &f);
	if (R_FAILED(rc))
		return rc;
	rc = fsFileGetSize(&f, &size);
	if (R_SUCCEEDED(rc))
	{
		const u64 want = (size > 0 && (u64)size < cap) ? (u64)size : (size > 0 ? cap : 0);
		u64 got = 0;
		if (want)
			rc = fsFileRead(&f, 0, buf, want, FsReadOption_None, &got);
		if (R_SUCCEEDED(rc))
		{
			*len = (size_t)got;
			if (got != want)
				rc = GFS_SHORT;
			else if (size > 0 && (u64)size > cap)
				rc = GFS_TOO_BIG;
		}
	}
	fsFileClose(&f);
	return rc;
}

uint32_t gfs_write(const char* path, const void* data, size_t len)
{
	char p[FS_MAX_PATH];
	FsFile f;
	if (!full(path, p))
		return GFS_TOO_LONG;
	fsFsDeleteFile(g_fs, p); // replace; fails harmlessly if there's none
	Result rc = fsFsCreateFile(g_fs, p, (s64)len, 0);
	if (R_FAILED(rc) || !len)
		return rc;
	rc = fsFsOpenFile(g_fs, p, FsOpenMode_Write, &f);
	if (R_FAILED(rc))
		return rc;
	rc = fsFileWrite(&f, 0, data, len, FsWriteOption_Flush);
	fsFileClose(&f);
	return rc;
}

uint32_t gfs_rename_file(const char* from, const char* to)
{
	char a[FS_MAX_PATH], b[FS_MAX_PATH];
	if (!full(from, a) || !full(to, b))
		return GFS_TOO_LONG;
	return fsFsRenameFile(g_fs, a, b);
}

uint32_t gfs_rename_dir(const char* from, const char* to)
{
	char a[FS_MAX_PATH], b[FS_MAX_PATH];
	if (!full(from, a) || !full(to, b))
		return GFS_TOO_LONG;
	return fsFsRenameDirectory(g_fs, a, b);
}

uint32_t gfs_delete_file(const char* path)
{
	char p[FS_MAX_PATH];
	if (!full(path, p))
		return GFS_TOO_LONG;
	return fsFsDeleteFile(g_fs, p);
}

uint32_t gfs_mkdir(const char* path)
{
	char p[FS_MAX_PATH];
	FsDirEntryType t;
	if (!full(path, p))
		return GFS_TOO_LONG;
	const Result rc = fsFsCreateDirectory(g_fs, p);
	if (R_SUCCEEDED(rc))
		return 0;
	if (R_SUCCEEDED(fsFsGetEntryType(g_fs, p, &t)))
		return t == FsDirEntryType_Dir ? 0 : GFS_NOT_DIR;
	return rc;
}

uint32_t gfs_rmdir(const char* path)
{
	char p[FS_MAX_PATH];
	if (!full(path, p))
		return GFS_TOO_LONG;
	return fsFsDeleteDirectory(g_fs, p);
}

uint32_t gfs_rmtree(const char* path)
{
	char p[FS_MAX_PATH];
	if (!full(path, p))
		return GFS_TOO_LONG;
	return fsFsDeleteDirectoryRecursively(g_fs, p);
}

uint32_t gfs_mtime(const char* path, uint64_t* modified, bool* valid)
{
	char p[FS_MAX_PATH];
	FsTimeStampRaw ts;
	*modified = 0;
	*valid = false;
	if (!full(path, p))
		return GFS_TOO_LONG;
	memset(&ts, 0, sizeof(ts));
	const Result rc = fsFsGetFileTimeStampRaw(g_fs, p, &ts);
	if (R_FAILED(rc))
		return rc;
	*modified = ts.modified;
	*valid = ts.is_valid != 0;
	return 0;
}

uint32_t gfs_list(const char* dir, bool dirs, bool files, gfs_list_cb cb, void* ctx)
{
	// Static: 0x310 bytes kept off the boot module's small stack (nothing lists two folders at once)
	static FsDirectoryEntry entry;
	char p[FS_MAX_PATH];
	FsDir d;
	if (!full(dir, p))
		return GFS_TOO_LONG;
	const u32 mode = (dirs ? FsDirOpenMode_ReadDirs : 0) | (files ? FsDirOpenMode_ReadFiles : 0) | FsDirOpenMode_NoFileSize;
	Result rc = fsFsOpenDirectory(g_fs, p, mode, &d);
	if (R_FAILED(rc))
		return rc;
	uint32_t out = 0;
	for (;;)
	{
		s64 n = 0;
		rc = fsDirRead(&d, &n, 1, &entry);
		if (R_FAILED(rc))
		{
			out = rc;
			break;
		}
		if (n == 0)
			break;
		entry.name[sizeof(entry.name) - 1] = 0;
		const uint32_t c = cb(dir, entry.name, entry.type == FsDirEntryType_Dir, ctx);
		if (c == GFS_STOP)
			break;
		if (c)
		{
			out = c;
			break;
		}
	}
	fsDirClose(&d);
	return out;
}
