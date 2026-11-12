// Added for Clearpane (2026-11-11): guard_fs.h on POSIX calls, for the CI's Linux tests. Behaves like the console's
// file system where the guard depends on it: a rename never replaces an existing file, a folder must exist before
// anything goes in it, and a path through a file counts as missing.
#include "guard_fs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ERR(e) (0x02000000u | (uint32_t)(e))

static char g_root[512];

void gfs_posix_init(const char* root)
{
	snprintf(g_root, sizeof(g_root), "%s", root);
}

const char* gfs_root(void)
{
	return g_root;
}

static bool full(const char* path, char* out, size_t cap)
{
	const size_t r = strlen(g_root), p = strlen(path);
	if (r + p + 1 > cap)
		return false;
	memcpy(out, g_root, r);
	memcpy(out + r, path, p + 1);
	if (r + p > 1 && out[r + p - 1] == '/')
		out[r + p - 1] = 0;
	return true;
}

int gfs_type(const char* path)
{
	char p[1024];
	struct stat st;
	if (!full(path, p, sizeof(p)))
		return GFS_ERROR;
	if (lstat(p, &st) != 0)
		return (errno == ENOENT || errno == ENOTDIR) ? GFS_MISSING : GFS_ERROR;
	return S_ISDIR(st.st_mode) ? GFS_DIR : GFS_FILE;
}

uint32_t gfs_read(const char* path, void* buf, size_t cap, size_t* len)
{
	char p[1024];
	struct stat st;
	*len = 0;
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	const int fd = open(p, O_RDONLY);
	if (fd < 0)
		return ERR(errno);
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode))
	{
		close(fd);
		return ERR(EISDIR);
	}
	const size_t size = (size_t)st.st_size;
	const size_t want = size < cap ? size : cap;
	size_t got = 0;
	while (got < want)
	{
		const ssize_t n = read(fd, (char*)buf + got, want - got);
		if (n <= 0)
			break;
		got += (size_t)n;
	}
	close(fd);
	*len = got;
	if (got != want)
		return GFS_SHORT;
	return size > cap ? GFS_TOO_BIG : 0;
}

uint32_t gfs_write(const char* path, const void* data, size_t len)
{
	char p[1024];
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	const int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return ERR(errno);
	size_t done = 0;
	while (done < len)
	{
		const ssize_t n = write(fd, (const char*)data + done, len - done);
		if (n <= 0)
			break;
		done += (size_t)n;
	}
	close(fd);
	return done == len ? 0 : ERR(EIO);
}

static uint32_t rename_checked(const char* from, const char* to, bool dir)
{
	char a[1024], b[1024];
	struct stat st;
	if (!full(from, a, sizeof(a)) || !full(to, b, sizeof(b)))
		return GFS_TOO_LONG;
	if (lstat(a, &st) != 0)
		return ERR(errno);
	if (dir != (S_ISDIR(st.st_mode) != 0))
		return ERR(dir ? ENOTDIR : EISDIR);
	if (lstat(b, &st) == 0)
		return GFS_EXISTS;
	return rename(a, b) == 0 ? 0 : ERR(errno);
}

uint32_t gfs_rename_file(const char* from, const char* to)
{
	return rename_checked(from, to, false);
}

uint32_t gfs_rename_dir(const char* from, const char* to)
{
	return rename_checked(from, to, true);
}

uint32_t gfs_delete_file(const char* path)
{
	char p[1024];
	struct stat st;
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	if (lstat(p, &st) != 0)
		return ERR(errno);
	if (S_ISDIR(st.st_mode))
		return ERR(EISDIR);
	return unlink(p) == 0 ? 0 : ERR(errno);
}

uint32_t gfs_mkdir(const char* path)
{
	char p[1024];
	struct stat st;
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	if (mkdir(p, 0755) == 0)
		return 0;
	const int e = errno;
	if (e == EEXIST && lstat(p, &st) == 0)
		return S_ISDIR(st.st_mode) ? 0 : GFS_NOT_DIR;
	return ERR(e);
}

uint32_t gfs_rmdir(const char* path)
{
	char p[1024];
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	return rmdir(p) == 0 ? 0 : ERR(errno);
}

static uint32_t rmtree_abs(const char* p)
{
	struct stat st;
	if (lstat(p, &st) != 0)
		return ERR(errno);
	if (!S_ISDIR(st.st_mode))
		return unlink(p) == 0 ? 0 : ERR(errno);
	DIR* d = opendir(p);
	if (!d)
		return ERR(errno);
	uint32_t rc = 0;
	struct dirent* e;
	while (!rc && (e = readdir(d)) != NULL)
	{
		char c[1024];
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if ((size_t)snprintf(c, sizeof(c), "%s/%s", p, e->d_name) >= sizeof(c))
			rc = GFS_TOO_LONG;
		else
			rc = rmtree_abs(c);
	}
	closedir(d);
	if (rc)
		return rc;
	return rmdir(p) == 0 ? 0 : ERR(errno);
}

uint32_t gfs_rmtree(const char* path)
{
	char p[1024];
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	return rmtree_abs(p);
}

uint32_t gfs_mtime(const char* path, uint64_t* modified, bool* valid)
{
	char p[1024];
	struct stat st;
	*modified = 0;
	*valid = false;
	if (!full(path, p, sizeof(p)))
		return GFS_TOO_LONG;
	if (stat(p, &st) != 0)
		return ERR(errno);
	*modified = (uint64_t)st.st_mtime;
	*valid = true;
	return 0;
}

uint32_t gfs_list(const char* dir, bool dirs, bool files, gfs_list_cb cb, void* ctx)
{
	char p[1024];
	if (!full(dir, p, sizeof(p)))
		return GFS_TOO_LONG;
	DIR* d = opendir(p);
	if (!d)
		return ERR(errno);
	uint32_t out = 0;
	struct dirent* e;
	while ((e = readdir(d)) != NULL)
	{
		char c[1024];
		struct stat st;
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if ((size_t)snprintf(c, sizeof(c), "%s/%s", p, e->d_name) >= sizeof(c) || lstat(c, &st) != 0)
			continue;
		const bool is_dir = S_ISDIR(st.st_mode);
		if ((is_dir && !dirs) || (!is_dir && !files))
			continue;
		const uint32_t r = cb(dir, e->d_name, is_dir, ctx);
		if (r == GFS_STOP)
			break;
		if (r)
		{
			out = r;
			break;
		}
	}
	closedir(d);
	return out;
}
