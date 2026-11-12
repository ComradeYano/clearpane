// Added for Clearpane (2026-11-11): the boot guard's file logic (see guard.h). The HOME Menu check at the end of this
// file is NXThemes Installer's update-detection module logic (ThemeSysmodule main.c by exelix, GPL-2.0), moved here
// unchanged apart from the file calls, so the same tests cover it.
#include "guard.h"
#include "guard_fs.h"

#include <string.h>

#define CONTENTS "/atmosphere/contents"
#define QL CONTENTS "/0100000000001000"
#define SELF_TID "00FF007468656D65" // this module's own folder: never in a list
#define PATHBUF GFS_PATH_MAX
#define NOTE_MAX 12 // per-file log lines per kind, so the log stays small

/* ---------------------------------------------------------------- log */

static char g_log[8192];
static size_t g_log_n;

void glog_reset(void)
{
	g_log_n = 0;
	g_log[0] = 0;
}

void glog(const char* s)
{
	while (*s && g_log_n + 1 < sizeof(g_log))
		g_log[g_log_n++] = *s++;
	g_log[g_log_n] = 0;
}

void glog_u(uint64_t v)
{
	char b[24];
	int i = (int)sizeof(b) - 1;
	b[i] = 0;
	do
	{
		b[--i] = (char)('0' + (int)(v % 10));
		v /= 10;
	} while (v && i > 0);
	glog(b + i);
}

void glog_x(uint64_t v)
{
	static const char digits[] = "0123456789abcdef";
	char b[24];
	int i = (int)sizeof(b) - 1;
	b[i] = 0;
	do
	{
		b[--i] = digits[v & 0xF];
		v >>= 4;
	} while (v && i > 2);
	b[--i] = 'x';
	b[--i] = '0';
	glog(b + i);
}

const char* glog_text(void)
{
	return g_log;
}

size_t glog_len(void)
{
	return g_log_n;
}

static void note(int* count, const char* what, const char* path)
{
	if (++*count > NOTE_MAX)
		return;
	glog("  ");
	glog(what);
	glog(" ");
	glog(path);
	glog("\n");
}

/* ---------------------------------------------------------------- strings */

// Copies or appends within a buffer; false (buffer left terminated) if it doesn't fit
static bool scpy(char* d, size_t cap, const char* s)
{
	size_t n = strlen(s);
	if (n >= cap)
	{
		if (cap)
			d[0] = 0;
		return false;
	}
	memcpy(d, s, n + 1);
	return true;
}

static bool scat(char* d, size_t cap, const char* s)
{
	size_t a = strlen(d), n = strlen(s);
	if (a + n >= cap)
		return false;
	memcpy(d + a, s, n + 1);
	return true;
}

static bool join3(char* d, size_t cap, const char* a, const char* b, const char* c)
{
	return scpy(d, cap, a) && scat(d, cap, b) && scat(d, cap, c);
}

static bool is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool is_alnum(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool printable(const char* s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7e)
			return false;
	return true;
}

bool guard_hash_ok(const char* h)
{
	size_t n = strlen(h);
	if (n == 0 || n > GUARD_HASH_MAX)
		return false;
	for (size_t i = 0; i < n; i++)
		if (!is_alnum(h[i]))
			return false;
	return true;
}

// A list may only name files under /atmosphere/contents/<16-digit title>/, never this module's own folder, with no
// "..", ".", "//" or characters a path can't have. A damaged or edited list can't make the guard move anything else.
static bool path_ok(const char* p)
{
	static const char prefix[] = CONTENTS "/";
	const size_t k = sizeof(prefix) - 1;
	const size_t n = strlen(p);
	if (n >= 256 || n < k + 18 || memcmp(p, prefix, k) != 0)
		return false;
	bool self = true;
	for (size_t i = 0; i < 16; i++)
	{
		char c = p[k + i];
		if (!is_hex(c))
			return false;
		if (c >= 'a' && c <= 'f')
			c = (char)(c - 'a' + 'A');
		if (c != SELF_TID[i])
			self = false;
	}
	if (self || p[k + 16] != '/' || p[n - 1] == '/')
		return false;
	for (size_t i = 0; i < n; i++)
	{
		const unsigned char c = (unsigned char)p[i];
		if (c < 0x20 || c > 0x7e || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
			c == '|')
			return false;
		if (c == '/' && p[i + 1] == '/')
			return false;
		if (c == '/' && p[i + 1] == '.' &&
			(p[i + 2] == '/' || p[i + 2] == 0 || (p[i + 2] == '.' && (p[i + 3] == '/' || p[i + 3] == 0))))
			return false;
	}
	return true;
}

/* ---------------------------------------------------------------- the list */

static char g_list[32768];
static const char* g_paths[GUARD_MAX_PATHS];
static int g_npaths;
static char g_hash[GUARD_HASH_MAX + 1];
static char g_fwname[0x20];

enum
{
	LOAD_NONE,
	LOAD_OK,
	LOAD_DAMAGED,
	LOAD_ERROR,
};

// Loads a list into g_paths / g_hash / g_fwname. A damaged list keeps every path line that's valid on its own.
static int load_list(const char* file)
{
	g_npaths = 0;
	g_hash[0] = 0;
	g_fwname[0] = 0;
	const int t = gfs_type(file);
	if (t == GFS_MISSING)
		return LOAD_NONE;
	if (t != GFS_FILE)
		return LOAD_ERROR;

	size_t len = 0;
	const uint32_t rc = gfs_read(file, g_list, sizeof(g_list) - 1, &len);
	bool damaged = false;
	if (rc == GFS_TOO_BIG)
		damaged = true;
	else if (rc != 0)
		return LOAD_ERROR;
	g_list[len] = 0;

	bool ended = false;
	int line = 0;
	char* p = g_list;
	char* const end = g_list + len;
	while (p < end)
	{
		char* nl = memchr(p, '\n', (size_t)(end - p));
		char* e = nl ? nl : end;
		*e = 0;
		if (e > p && e[-1] == '\r')
			e[-1] = 0;

		if (ended)
		{
			if (*p)
				damaged = true; // anything after "end"
		}
		else if (line == 0)
		{
			if (strcmp(p, "clearpane-guard 1") != 0)
				damaged = true;
		}
		else if (line == 1)
		{
			if (strncmp(p, "hash ", 5) == 0 && guard_hash_ok(p + 5))
				scpy(g_hash, sizeof(g_hash), p + 5);
			else
				damaged = true;
		}
		else if (line == 2)
		{
			if (!(strncmp(p, "firmware ", 9) == 0 && printable(p + 9) && scpy(g_fwname, sizeof(g_fwname), p + 9)))
				damaged = true;
		}
		else if (strcmp(p, "end") == 0)
			ended = true;
		else if (path_ok(p) && g_npaths < GUARD_MAX_PATHS)
			g_paths[g_npaths++] = p;
		else
			damaged = true;

		line++;
		p = nl ? nl + 1 : end;
	}
	if (!ended || !g_hash[0])
		damaged = true;
	return damaged ? LOAD_DAMAGED : LOAD_OK;
}

/* ---------------------------------------------------------------- moving files */

static char g_made_dir[PATHBUF]; // the last folder ensure_parents made sure of

// Creates a file's missing parent folders
static uint32_t ensure_parents(const char* path)
{
	char buf[PATHBUF];
	if (!scpy(buf, sizeof(buf), path))
		return GFS_TOO_LONG;
	char* slash = strrchr(buf, '/');
	if (!slash || slash == buf)
		return 0;
	*slash = 0;
	if (strcmp(buf, g_made_dir) == 0)
		return 0;
	if (gfs_type(buf) != GFS_DIR)
	{
		for (char* q = buf + 1;; q++)
		{
			if (*q != '/' && *q != 0)
				continue;
			const char c = *q;
			*q = 0;
			const uint32_t rc = gfs_mkdir(buf);
			*q = c;
			if (rc)
				return rc;
			if (c == 0)
				break;
		}
	}
	scpy(g_made_dir, sizeof(g_made_dir), buf);
	return 0;
}

// Removes a file's parent folders while they're empty, never `stop` or anything above it
static void remove_empty_parents(const char* path, const char* stop)
{
	char buf[PATHBUF];
	const size_t stop_len = strlen(stop);
	if (!scpy(buf, sizeof(buf), path) || strncmp(buf, stop, stop_len) != 0 || buf[stop_len] != '/')
		return;
	for (;;)
	{
		char* slash = strrchr(buf, '/');
		if (!slash)
			return;
		*slash = 0;
		if (strlen(buf) <= stop_len)
			return;
		if (gfs_rmdir(buf) != 0)
			return; // not empty, or already gone
		g_made_dir[0] = 0;
	}
}

// Moves a file into a stored set, replacing an older copy there (Clearpane can rebuild it at any time)
static uint32_t move_into_set(const char* src, const char* dst, int* replaced)
{
	uint32_t rc = ensure_parents(dst);
	if (rc)
		return rc;
	if (gfs_type(dst) == GFS_FILE)
	{
		rc = gfs_delete_file(dst);
		if (rc)
			return rc;
		if (replaced)
			(*replaced)++;
	}
	return gfs_rename_file(src, dst);
}

// The active list's files leave /atmosphere/contents/ for sets/<hash>/, then the list follows them
static void move_aside(const char* hash, GuardResult* r)
{
	char set[PATHBUF], dst[PATHBUF], off[PATHBUF];
	int notes_off = 0, notes_failed = 0;
	join3(set, sizeof(set), GUARD_SETS, "/", hash);
	for (int i = 0; i < g_npaths; i++)
	{
		const char* src = g_paths[i];
		const int t = gfs_type(src);
		if (t == GFS_MISSING)
			continue; // moved by an earlier boot that was cut off, or never there
		if (t != GFS_FILE)
		{
			r->failed++;
			note(&notes_failed, "not a file:", src);
			continue;
		}
		if (join3(dst, sizeof(dst), set, src, "") && move_into_set(src, dst, &r->replaced) == 0)
		{
			r->moved_aside++;
			continue;
		}
		// It can't go into the set: a name no app opens still gives a stock boot
		if (join3(off, sizeof(off), src, ".cpoff", ""))
		{
			if (gfs_type(off) == GFS_FILE)
				gfs_delete_file(off);
			if (gfs_rename_file(src, off) == 0)
			{
				r->cpoff++;
				note(&notes_off, "renamed in place:", src);
				continue;
			}
		}
		r->failed++;
		note(&notes_failed, "couldn't move:", src);
	}

	if (!join3(dst, sizeof(dst), set, "/guard.txt", "") || move_into_set(GUARD_LIST, dst, NULL) != 0)
	{
		r->list_stuck = 1;
		glog("  the list couldn't follow its files; the next boot tries again\n");
	}
	for (int i = 0; i < g_npaths; i++)
		remove_empty_parents(g_paths[i], CONTENTS);
}

// Moves the active list's files back from sets/<hash>/ where they're still there. Never replaces a file in contents/.
static void finish_restore(const char* hash, GuardResult* r)
{
	char set[PATHBUF], src[PATHBUF];
	int notes_kept = 0, notes_failed = 0;
	join3(set, sizeof(set), GUARD_SETS, "/", hash);
	for (int i = 0; i < g_npaths; i++)
	{
		const char* dst = g_paths[i];
		if (!join3(src, sizeof(src), set, dst, "") || gfs_type(src) != GFS_FILE)
			continue; // already back
		if (gfs_type(dst) != GFS_MISSING)
		{
			r->kept++;
			note(&notes_kept, "kept the file already at", dst);
			continue;
		}
		if (ensure_parents(dst) != 0 || gfs_rename_file(src, dst) != 0)
		{
			r->failed++;
			note(&notes_failed, "couldn't move back:", dst);
			continue;
		}
		r->restored++;
	}
	for (int i = 0; i < g_npaths; i++)
		if (join3(src, sizeof(src), set, g_paths[i], ""))
			remove_empty_parents(src, GUARD_DIR);
}

// A set stored for the running firmware: the list goes back first, so a boot that's cut off from here on finishes
// the job in whichever direction applies
static void restore_set(const char* hash, GuardResult* r)
{
	char list[PATHBUF];
	if (!join3(list, sizeof(list), GUARD_SETS "/", hash, "/guard.txt"))
		return;
	const int l = load_list(list);
	if (l == LOAD_NONE)
		return;
	r->stored = 1;
	if (l != LOAD_OK || strcmp(g_hash, hash) != 0)
	{
		glog("stored set for this firmware: its list is damaged, so it stays stored\n");
		return;
	}
	if (gfs_rename_file(list, GUARD_LIST) != 0)
	{
		glog("stored set for this firmware: its list couldn't be moved back, so it stays stored\n");
		return;
	}
	finish_restore(hash, r);
	glog("stored set for this firmware: ");
	glog_u((uint64_t)r->restored);
	glog(" files moved back");
	if (r->kept)
	{
		glog(", ");
		glog_u((uint64_t)r->kept);
		glog(" left stored because another file is in their place");
	}
	glog("\n");
}

/* ---------------------------------------------------------------- NXThemes Installer's HOME Menu check */
// The stock module's process_qlaunch(): version_hash.bin against the running firmware; on a mismatch romfs/ moves to
// bak_<hash>/ and a backup made for this firmware comes back; at most 3 backups; anything else deletes the folder.

#define VERSION_FILE QL "/version_hash.bin"
#define OLD_VERSION_FILE "old_version_hash.bin"

enum
{
	VC_FAILURE,
	VC_SAME,
	VC_NO_THEME,
	VC_MISMATCH,
};

static bool read_hash40(const char* path, uint8_t out[0x40])
{
	size_t len = 0;
	memset(out, 0, 0x40);
	const uint32_t rc = gfs_read(path, out, 0x40, &len);
	out[0x3f] = 0;
	return (rc == 0 || rc == GFS_TOO_BIG) && len == 0x40;
}

static int version_check(const GuardFirmware* fw, uint8_t installed[0x40])
{
	if (gfs_type(VERSION_FILE) != GFS_FILE)
		return gfs_type(QL "/romfs") == GFS_DIR ? VC_FAILURE : VC_NO_THEME; // a theme of unknown version: delete it
	if (!read_hash40(VERSION_FILE, installed))
		return VC_FAILURE;
	bool empty = true;
	for (int i = 0; i < 0x40; i++)
		if (installed[i])
			empty = false;
	if (empty)
		return VC_FAILURE;
	return memcmp(installed, fw->raw, 0x40) == 0 ? VC_SAME : VC_MISMATCH;
}

typedef struct
{
	const GuardFirmware* fw;
	bool restored;
} RestoreCtx;

static uint32_t restore_cb(const char* dir, const char* name, bool is_dir, void* vctx)
{
	RestoreCtx* c = (RestoreCtx*)vctx;
	char p[PATHBUF], d[PATHBUF];
	uint8_t h[0x40];
	(void)is_dir;
	if (strlen(name) > 0x100)
		return 0;
	if (!join3(d, sizeof(d), dir, "/", name) || !join3(p, sizeof(p), d, "/", OLD_VERSION_FILE))
		return 0;
	if (gfs_type(p) != GFS_FILE || !read_hash40(p, h) || memcmp(h, c->fw->raw, 0x40) != 0)
		return 0;
	uint32_t rc = gfs_rename_file(p, VERSION_FILE);
	if (rc)
		return rc;
	rc = gfs_rename_dir(d, QL "/romfs");
	if (rc)
		return rc;
	c->restored = true;
	return GFS_STOP;
}

static bool restore_current(const GuardFirmware* fw, bool* restored)
{
	RestoreCtx c = {fw, false};
	const uint32_t rc = gfs_list(QL, true, false, restore_cb, &c);
	*restored = c.restored;
	return rc == 0;
}

static bool backup_romfs(const uint8_t installed[0x40])
{
	char bak[PATHBUF], p[PATHBUF];
	// The installed hash is text ending in 0 (byte 0x3f is cleared); the stock module uses it as is in the name
	if (!join3(bak, sizeof(bak), QL, "/bak_", (const char*)installed))
		return false;
	if (gfs_type(bak) == GFS_DIR && gfs_rmtree(bak) != 0)
		return false;
	if (gfs_rename_dir(QL "/romfs", bak) != 0)
		return false;
	if (!join3(p, sizeof(p), bak, "/", OLD_VERSION_FILE))
		return false;
	return gfs_rename_file(VERSION_FILE, p) == 0;
}

typedef struct
{
	bool have;
	uint64_t oldest;
	char name[0x110];
	int count;
} OldCtx;

static uint32_t old_cb(const char* dir, const char* name, bool is_dir, void* vctx)
{
	OldCtx* c = (OldCtx*)vctx;
	char p[PATHBUF];
	(void)is_dir;
	if (strlen(name) > 0x100)
		return 0;
	if (!join3(p, sizeof(p), dir, "/", name) || !scat(p, sizeof(p), "/" OLD_VERSION_FILE))
		return 0;
	if (gfs_type(p) != GFS_FILE)
		return 0; // not a backup folder
	uint64_t m = 0;
	bool valid = false;
	const uint32_t rc = gfs_mtime(p, &m, &valid);
	if (rc)
		return rc;
	if (!valid)
		return 0;
	c->count++;
	if (!c->have || m < c->oldest)
	{
		c->have = true;
		c->oldest = m;
		scpy(c->name, sizeof(c->name), name);
	}
	return 0;
}

static bool remove_old(void)
{
	OldCtx c;
	memset(&c, 0, sizeof(c));
	if (gfs_list(QL, true, false, old_cb, &c) != 0)
		return false;
	if (c.count > 3)
	{
		char p[PATHBUF];
		return join3(p, sizeof(p), QL, "/", c.name) && gfs_rmtree(p) == 0;
	}
	return true;
}

static int stock_check(const GuardFirmware* fw)
{
	if (gfs_type("/config/themes/force_delete") == GFS_FILE)
	{
		gfs_delete_file("/config/themes/force_delete");
		gfs_rmtree(QL);
		return STOCK_FORCE_DELETED;
	}
	const bool no_backups = gfs_type("/config/themes/no_backups") == GFS_FILE;
	uint8_t installed[0x40];
	bool restored = false;
	switch (version_check(fw, installed))
	{
	case VC_SAME:
		return STOCK_SAME;
	case VC_NO_THEME:
		if (no_backups || gfs_type(QL) != GFS_DIR)
			return STOCK_NO_THEME;
		if (!restore_current(fw, &restored))
			break;
		return restored ? STOCK_RESTORED : STOCK_NO_THEME;
	case VC_MISMATCH:
		if (no_backups)
			break;
		if (!backup_romfs(installed) || !restore_current(fw, &restored) || !remove_old())
			break;
		return STOCK_BACKED_UP;
	default:
		break;
	}
	gfs_rmtree(QL);
	return STOCK_DELETED;
}

static const char* stock_text(int s)
{
	switch (s)
	{
	case STOCK_SKIPPED:
		return "skipped (a Clearpane list covers the HOME Menu folder)";
	case STOCK_SAME:
		return "version_hash.bin matches";
	case STOCK_NO_THEME:
		return "no theme";
	case STOCK_RESTORED:
		return "restored a bak_ backup made for this firmware";
	case STOCK_BACKED_UP:
		return "made for another firmware: romfs moved to bak_<hash>";
	case STOCK_DELETED:
		return "deleted the HOME Menu folder (stock rule)";
	case STOCK_FORCE_DELETED:
		return "deleted the HOME Menu folder (force_delete)";
	default:
		return "?";
	}
}

/* ---------------------------------------------------------------- the boot */

void guard_run(const GuardFirmware* fw_in, GuardResult* r)
{
	GuardFirmware fw = *fw_in;
	memset(r, 0, sizeof(*r));
	g_made_dir[0] = 0;
	if (!fw.known || !guard_hash_ok(fw.hash))
	{
		fw.known = false;
		fw.hash[0] = 0;
	}
	if (gfs_type(GUARD_SWITCH) == GFS_FILE)
	{
		r->test_switch = true;
		memset(&fw, 0, sizeof(fw));
		fw.known = true;
		scpy(fw.hash, sizeof(fw.hash), GUARD_TEST_HASH);
		memcpy(fw.raw, GUARD_TEST_HASH, sizeof(GUARD_TEST_HASH) - 1);
		scpy(fw.display, sizeof(fw.display), "test");
	}
	scpy(r->running, sizeof(r->running), fw.display[0] ? fw.display : "unknown");

	glog("firmware: ");
	glog(r->running);
	glog(fw.known ? ", hash " : ", hash unknown");
	glog(fw.hash);
	glog(r->test_switch ? " (the test switch is on: acting as if the firmware were different)\n" : "\n");

	// 1. The active list
	const int l = load_list(GUARD_LIST);
	r->listed = g_npaths;
	scpy(r->list_hash, sizeof(r->list_hash), g_hash);
	scpy(r->list_firmware, sizeof(r->list_firmware), g_fwname);
	if (l == LOAD_NONE)
	{
		r->list = GUARD_LIST_NONE;
		glog("list: none\n");
	}
	else if (l == LOAD_ERROR)
	{
		r->list = GUARD_LIST_UNREADABLE;
		glog("list: couldn't be read\n");
	}
	else
	{
		glog("list: ");
		glog_u((uint64_t)g_npaths);
		glog(" files, made for ");
		glog(g_fwname[0] ? g_fwname : "?");
		glog(" (hash ");
		glog(g_hash[0] ? g_hash : "?");
		glog(")\n");
		if (l == LOAD_DAMAGED)
		{
			r->list = GUARD_LIST_DAMAGED;
			glog("list: damaged; moving the files it names to sets/" GUARD_DAMAGED "\n");
			move_aside(GUARD_DAMAGED, r);
		}
		else if (fw.known && strcmp(g_hash, fw.hash) == 0)
		{
			char set[PATHBUF];
			r->list = GUARD_LIST_MATCH;
			glog("list: made for the running firmware\n");
			// A restore that was cut off: files still waiting in the stored set
			if (join3(set, sizeof(set), GUARD_SETS, "/", fw.hash) && gfs_type(set) == GFS_DIR)
			{
				finish_restore(fw.hash, r);
				glog("list: finished moving back ");
				glog_u((uint64_t)r->restored);
				glog(" files\n");
			}
		}
		else
		{
			r->list = GUARD_LIST_OTHER;
			glog("list: made for another firmware; moving its files to sets/");
			glog(g_hash);
			glog("\n");
			move_aside(g_hash, r);
		}
		if (r->moved_aside || r->cpoff || r->failed)
		{
			glog("list: ");
			glog_u((uint64_t)r->moved_aside);
			glog(" moved aside, ");
			glog_u((uint64_t)r->cpoff);
			glog(" renamed in place, ");
			glog_u((uint64_t)r->failed);
			glog(" couldn't be moved, ");
			glog_u((uint64_t)r->replaced);
			glog(" older stored copies replaced\n");
		}
	}

	// 2. NXThemes Installer's HOME Menu check, unless a Clearpane list still covers that folder
	r->stock = gfs_type(GUARD_LIST) == GFS_MISSING ? stock_check(&fw) : STOCK_SKIPPED;
	glog("HOME Menu check (NXThemes): ");
	glog(stock_text(r->stock));
	glog("\n");

	// 3. A set stored for the running firmware
	if (fw.known && gfs_type(GUARD_LIST) == GFS_MISSING)
		restore_set(fw.hash, r);

	glog("result: ");
	glog(guard_summary(r));
	glog("\n");
}

const char* guard_summary(const GuardResult* r)
{
	static char s[160];
	if (r->list == GUARD_LIST_UNREADABLE)
		return "problem: the guard list couldn't be read";
	if (r->failed || r->cpoff || r->list_stuck)
		return "problem: some files couldn't be moved into a stored set (see below)";
	if (r->list == GUARD_LIST_DAMAGED)
		return "switched off: the guard list was damaged (its files are in sets/damaged)";
	if (r->restored)
		return r->kept ? "switched back on for this firmware, but other files are in some of its places"
					   : "switched back on for this firmware";
	if (r->list == GUARD_LIST_OTHER)
	{
		if (r->test_switch)
			return "switched off by the test switch";
		join3(s, sizeof(s), "switched off: made for ", r->list_firmware[0] ? r->list_firmware : "another firmware",
			  ", this console runs ");
		scat(s, sizeof(s), r->running);
		return s;
	}
	if (r->list == GUARD_LIST_MATCH)
		return r->kept ? "on, but other files are in some of its places" : "nothing to do";
	if (r->stored)
		return "problem: the set stored for this firmware couldn't be restored";
	return "no Clearpane list";
}
