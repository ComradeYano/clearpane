// Added for Clearpane (2026-11-11): the boot guard's file logic (see guard.h). The HOME Menu check at the end of this
// file is NXThemes Installer's update-detection module logic (ThemeSysmodule main.c by exelix, GPL-2.0), moved here
// unchanged apart from the file calls, so the same tests cover it.
// 2026-12-23: two styles that follow System Settings > Themes: a style in every list, a stored set per firmware and
// style, and the swap between them.
#include "guard.h"
#include "guard_fs.h"
#ifdef GUARD_TESTS
#define GUARD_CUT_CALLS
#include "guard_cut.h" // the scenario tests only: a power cut after any step, or any one step failing
#endif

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

/* ---------------------------------------------------------------- the lists */

typedef struct
{
	char text[32768];
	const char* paths[GUARD_MAX_PATHS]; // into text
	int count;
	int style; // GUARD_STYLE_*
	char hash[GUARD_HASH_MAX + 1];
	char firmware[0x20];
} List;

static List g_active; // /config/clearpane/guard.txt
static List g_stored; // a stored set's

enum
{
	LOAD_NONE,
	LOAD_OK,
	LOAD_DAMAGED,
	LOAD_ERROR,
};

static const char* style_name(int style)
{
	return style == GUARD_STYLE_LIGHT ? "light" : style == GUARD_STYLE_DARK ? "dark" : "unknown";
}

static int style_from(const char* s)
{
	if (strcmp(s, "dark") == 0)
		return GUARD_STYLE_DARK;
	return strcmp(s, "light") == 0 ? GUARD_STYLE_LIGHT : GUARD_STYLE_UNKNOWN;
}

// Loads a list. A damaged one keeps every path line that's valid on its own.
static int load_list(List* l, const char* file)
{
	l->count = 0;
	l->style = GUARD_STYLE_UNKNOWN;
	l->hash[0] = 0;
	l->firmware[0] = 0;
	const int t = gfs_type(file);
	if (t == GFS_MISSING)
		return LOAD_NONE;
	if (t != GFS_FILE)
		return LOAD_ERROR;

	size_t len = 0;
	const uint32_t rc = gfs_read(file, l->text, sizeof(l->text) - 1, &len);
	bool damaged = false;
	if (rc == GFS_TOO_BIG)
		damaged = true;
	else if (rc != 0)
		return LOAD_ERROR;
	l->text[len] = 0;

	bool ended = false;
	int version = 0;
	int line = 0;
	char* p = l->text;
	char* const end = l->text + len;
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
			if (strcmp(p, "clearpane-guard 2") == 0)
				version = 2;
			else if (strcmp(p, "clearpane-guard 1") == 0)
			{
				version = 1; // Clearpane 1.0.0's: its one style is dark
				l->style = GUARD_STYLE_DARK;
			}
			else
				damaged = true;
		}
		else if (line == 1)
		{
			if (strncmp(p, "hash ", 5) == 0 && guard_hash_ok(p + 5))
				scpy(l->hash, sizeof(l->hash), p + 5);
			else
				damaged = true;
		}
		else if (line == 2)
		{
			if (!(strncmp(p, "firmware ", 9) == 0 && printable(p + 9) && scpy(l->firmware, sizeof(l->firmware), p + 9)))
				damaged = true;
		}
		else if (line == 3 && version == 2 && strncmp(p, "style ", 6) == 0)
			l->style = style_from(p + 6);
		else if (strcmp(p, "end") == 0)
			ended = true;
		else if (path_ok(p) && l->count < GUARD_MAX_PATHS)
			l->paths[l->count++] = p;
		else
			damaged = true;

		line++;
		p = nl ? nl + 1 : end;
	}
	if (!ended || !l->hash[0] || l->style == GUARD_STYLE_UNKNOWN)
		damaged = true;
	return damaged ? LOAD_DAMAGED : LOAD_OK;
}

// Where a style's set is stored: sets/<hash>-<style>. Clearpane 1.0.0's guard stored its one style, dark, in
// sets/<hash>, which is looked at second.
#define SET_FOLDERS 2

static bool set_folder(char* d, size_t cap, const char* hash, int style, int k)
{
	if (k == 0)
		return join3(d, cap, GUARD_SETS "/", hash, style == GUARD_STYLE_LIGHT ? "-light" : "-dark");
	return style == GUARD_STYLE_DARK && join3(d, cap, GUARD_SETS "/", hash, "");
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

// Removes the folders a list's files left empty under a prefix ("" for contents/ itself, or a stored set), never `stop`
// or anything above it. A folder that's already gone doesn't stop the ones above it: the boot that removed it may have
// been cut off right there.
static void remove_empty_folders(const List* l, const char* prefix, const char* stop)
{
	static char buf[PATHBUF], last[PATHBUF];
	const size_t stop_len = strlen(stop);
	last[0] = 0;
	for (int i = 0; i < l->count; i++)
	{
		char* slash = join3(buf, sizeof(buf), prefix, l->paths[i], "") ? strrchr(buf, '/') : NULL;
		if (!slash)
			continue;
		*slash = 0;
		if (strcmp(buf, last) == 0)
			continue; // a folder's files stand together in a list: once is enough
		scpy(last, sizeof(last), buf);
		while (strlen(buf) > stop_len && strncmp(buf, stop, stop_len) == 0 && buf[stop_len] == '/')
		{
			if (gfs_rmdir(buf) == 0)
				g_made_dir[0] = 0;
			else if (gfs_type(buf) != GFS_MISSING)
				break; // not empty
			*strrchr(buf, '/') = 0;
		}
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

// Another firmware's or a damaged list: its files leave /atmosphere/contents/ for a stored set, whatever it takes, then
// the list follows them
static void move_aside(const List* l, const char* set, GuardResult* r)
{
	static char dst[PATHBUF], off[PATHBUF];
	int notes_off = 0, notes_failed = 0;
	for (int i = 0; i < l->count; i++)
	{
		const char* src = l->paths[i];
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
	// The folders left empty go before the list does. Until the list has moved, the next boot knows this job isn't
	// finished; without a list NXThemes' check runs, and it deletes a HOME Menu folder that has romfs/ but no
	// version_hash.bin.
	remove_empty_folders(l, "", CONTENTS);
	if (!join3(dst, sizeof(dst), set, "/guard.txt", "") || move_into_set(GUARD_LIST, dst, NULL) != 0)
	{
		r->list_stuck = 1;
		glog("  the list couldn't follow its files; the next boot tries again\n");
	}
}

// Moves a list's files back from its stored set where they're still there. Never replaces a file in contents/.
static void finish_restore(const List* l, GuardResult* r)
{
	static char set[SET_FOLDERS][PATHBUF], src[PATHBUF];
	bool there[SET_FOLDERS], any = false;
	int notes_kept = 0, notes_failed = 0;
	for (int k = 0; k < SET_FOLDERS; k++)
	{
		there[k] = set_folder(set[k], sizeof(set[k]), l->hash, l->style, k) && gfs_type(set[k]) == GFS_DIR;
		any = any || there[k];
	}
	if (!any)
		return; // the usual boot: nothing of this set is stored
	for (int i = 0; i < l->count; i++)
	{
		const char* dst = l->paths[i];
		int k = 0;
		while (k < SET_FOLDERS &&
			   !(there[k] && join3(src, sizeof(src), set[k], dst, "") && gfs_type(src) == GFS_FILE))
			k++;
		if (k == SET_FOLDERS)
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
	for (int k = 0; k < SET_FOLDERS; k++)
		if (there[k])
			remove_empty_folders(l, set[k], GUARD_DIR);
}

/* ---------------------------------------------------------------- stored sets */

// Loads the list of the set stored for a firmware and style into g_stored, if it has a good one. `file` is that list.
static bool load_stored(const char* hash, int style, int k, char* file, size_t cap, GuardResult* r)
{
	if (!set_folder(file, cap, hash, style, k) || !scat(file, cap, "/guard.txt"))
		return false;
	const int l = load_list(&g_stored, file);
	if (l == LOAD_NONE)
		return false;
	r->stored = 1;
	if (l == LOAD_OK && strcmp(g_stored.hash, hash) == 0 && g_stored.style == style)
		return true;
	glog("stored ");
	glog(style_name(style));
	glog(" set for this firmware: its list is damaged, so it stays stored\n");
	return false;
}

// A set stored for the running firmware goes back into place: the setting's style if there is one, else the other. The
// list goes first, so a boot that's cut off from here on finishes the job in whichever direction applies.
static void restore_set(const GuardFirmware* fw, GuardResult* r)
{
	static char file[PATHBUF];
	const int first = fw->style == GUARD_STYLE_LIGHT ? GUARD_STYLE_LIGHT : GUARD_STYLE_DARK;
	const int second = first == GUARD_STYLE_LIGHT ? GUARD_STYLE_DARK : GUARD_STYLE_LIGHT;
	for (int i = 0; i < 2 * SET_FOLDERS; i++)
	{
		const int style = i < SET_FOLDERS ? first : second;
		if (!load_stored(fw->hash, style, i % SET_FOLDERS, file, sizeof(file), r))
			continue;
		glog("stored ");
		glog(style_name(style));
		glog(" set for this firmware: ");
		if (gfs_rename_file(file, GUARD_LIST) != 0)
		{
			glog("its list couldn't be moved back, so it stays stored\n");
			continue;
		}
		glog("moving it back\n");
		finish_restore(&g_stored, r);
		r->now = style;
		glog("  ");
		glog_u((uint64_t)r->restored);
		glog(" files moved back");
		if (r->kept)
		{
			glog(", ");
			glog_u((uint64_t)r->kept);
			glog(" left stored because another file is in their place");
		}
		glog("\n");
		return;
	}
}

/* ---------------------------------------------------------------- changing the style */

// The active style makes room for the other one: its files go into its stored set, then its list. All or nothing: if
// something can't be moved, everything goes back and the old style stays, so the two are never mixed.
static bool swap_out(const List* l, GuardResult* r)
{
	static char set[PATHBUF], dst[PATHBUF];
	static GuardResult back;
	int notes = 0, moved = 0;
	bool ok = set_folder(set, sizeof(set), l->hash, l->style, 0);
	for (int i = 0; ok && i < l->count; i++)
	{
		const char* src = l->paths[i];
		const int t = gfs_type(src);
		if (t == GFS_MISSING || t == GFS_DIR)
			continue; // moved by an earlier boot that was cut off, or never there; a folder isn't ours
		ok = t == GFS_FILE && join3(dst, sizeof(dst), set, src, "") && move_into_set(src, dst, &r->replaced) == 0;
		if (ok)
			moved++;
		else
			note(&notes, "couldn't move:", src);
	}
	if (ok)
	{
		remove_empty_folders(l, "", CONTENTS); // before the list moves, as in move_aside
		ok = join3(dst, sizeof(dst), set, "/guard.txt", "") && move_into_set(GUARD_LIST, dst, NULL) == 0;
		if (!ok)
			note(&notes, "couldn't move:", GUARD_LIST);
	}
	if (ok)
	{
		r->moved_aside += moved;
		return true;
	}
	memset(&back, 0, sizeof(back));
	finish_restore(l, &back);
	r->failed += back.failed;
	glog("  ");
	glog_u((uint64_t)back.restored);
	glog(" files put back\n");
	return false;
}

// The active list is for the running firmware, but in the other style than the setting's. True if it made room for the
// setting's style, which restore_set() then brings in.
static bool change_style(const GuardFirmware* fw, GuardResult* r)
{
	static char file[PATHBUF];
	bool have = false;
	for (int k = 0; k < SET_FOLDERS && !have; k++)
		have = load_stored(fw->hash, fw->style, k, file, sizeof(file), r);
	if (!have && !r->stored)
	{
		r->swap = GUARD_SWAP_MISSING;
		glog("style: the ");
		glog(style_name(fw->style));
		glog(" style isn't installed, so nothing changes\n");
		return false;
	}
	if (have)
	{
		glog("style: moving the ");
		glog(style_name(g_active.style));
		glog(" style to its stored set\n");
	}
	if (!have || !swap_out(&g_active, r))
	{
		r->swap = GUARD_SWAP_FAILED;
		return false;
	}
	r->swap = GUARD_SWAP_DONE;
	r->now = GUARD_STYLE_UNKNOWN;
	glog("  ");
	glog_u((uint64_t)r->moved_aside);
	glog(" files moved\n");
	return true;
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
	static char set[PATHBUF];
	GuardFirmware fw = *fw_in;
	memset(r, 0, sizeof(*r));
	g_made_dir[0] = 0;
	if (!fw.known || !guard_hash_ok(fw.hash))
	{
		fw.known = false;
		fw.hash[0] = 0;
	}
	if (fw.style != GUARD_STYLE_DARK && fw.style != GUARD_STYLE_LIGHT)
		fw.style = GUARD_STYLE_UNKNOWN;
	if (gfs_type(GUARD_SWITCH) == GFS_FILE)
	{
		const int style = fw.style; // the switch pretends another firmware, not another setting
		r->test_switch = true;
		memset(&fw, 0, sizeof(fw));
		fw.known = true;
		scpy(fw.hash, sizeof(fw.hash), GUARD_TEST_HASH);
		memcpy(fw.raw, GUARD_TEST_HASH, sizeof(GUARD_TEST_HASH) - 1);
		scpy(fw.display, sizeof(fw.display), "test");
		fw.style = style;
	}
	scpy(r->running, sizeof(r->running), fw.display[0] ? fw.display : "unknown");
	r->setting = fw.style;

	glog("firmware: ");
	glog(r->running);
	glog(fw.known ? ", hash " : ", hash unknown");
	glog(fw.hash);
	glog(r->test_switch ? " (the test switch is on: acting as if the firmware were different)\n" : "\n");
	glog(fw.style == GUARD_STYLE_LIGHT  ? "style: light (Basic Light)\n"
		 : fw.style == GUARD_STYLE_DARK ? "style: dark (Basic Dark)\n"
										: "style: the setting couldn't be read, so the style isn't changed\n");

	// 1. The active list
	const int l = load_list(&g_active, GUARD_LIST);
	bool swapping = false;
	r->listed = g_active.count;
	r->list_style = g_active.style;
	scpy(r->list_hash, sizeof(r->list_hash), g_active.hash);
	scpy(r->list_firmware, sizeof(r->list_firmware), g_active.firmware);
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
		glog_u((uint64_t)g_active.count);
		glog(" files, style ");
		glog(style_name(g_active.style));
		glog(", made for ");
		glog(g_active.firmware[0] ? g_active.firmware : "?");
		glog(" (hash ");
		glog(g_active.hash[0] ? g_active.hash : "?");
		glog(")\n");
		if (l == LOAD_DAMAGED)
		{
			r->list = GUARD_LIST_DAMAGED;
			glog("list: damaged; moving the files it names to sets/" GUARD_DAMAGED "\n");
			move_aside(&g_active, GUARD_SETS "/" GUARD_DAMAGED, r);
		}
		else if (fw.known && strcmp(g_active.hash, fw.hash) == 0)
		{
			r->list = GUARD_LIST_MATCH;
			r->now = g_active.style;
			glog("list: made for the running firmware\n");
			if (fw.style != GUARD_STYLE_UNKNOWN && fw.style != g_active.style)
				swapping = change_style(&fw, r);
			if (!swapping)
			{
				// A restore that was cut off: files still waiting in the stored set
				finish_restore(&g_active, r);
				if (r->restored)
				{
					glog("list: finished moving back ");
					glog_u((uint64_t)r->restored);
					glog(" files\n");
				}
			}
		}
		else
		{
			r->list = GUARD_LIST_OTHER;
			set_folder(set, sizeof(set), g_active.hash, g_active.style, 0);
			glog("list: made for another firmware; moving its files to ");
			glog(set + sizeof(GUARD_DIR)); // "sets/<hash>-<style>"
			glog("\n");
			move_aside(&g_active, set, r);
		}
		if (!swapping && (r->moved_aside || r->cpoff || r->failed))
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

	// 2. NXThemes Installer's HOME Menu check, unless a Clearpane list covers that folder: one still does, or one does
	//    again after step 3
	r->stock = !swapping && gfs_type(GUARD_LIST) == GFS_MISSING ? stock_check(&fw) : STOCK_SKIPPED;
	glog("HOME Menu check (NXThemes): ");
	glog(stock_text(r->stock));
	glog("\n");

	// 3. A set stored for the running firmware
	if (fw.known && gfs_type(GUARD_LIST) == GFS_MISSING)
		restore_set(&fw, r);
	if (r->swap == GUARD_SWAP_DONE && r->now != fw.style)
		r->swap = GUARD_SWAP_FAILED; // the setting's style couldn't come in, so the other one is back

	glog("result: ");
	glog(guard_summary(r));
	glog("\n");
}

const char* guard_summary(const GuardResult* r)
{
	static const char others[] = ", but other files are in some of its places";
	static char s[200];
	const char* want = style_name(r->setting);
	if (r->list == GUARD_LIST_UNREADABLE)
		return "problem: the guard list couldn't be read";
	if (r->swap == GUARD_SWAP_FAILED)
	{
		join3(s, sizeof(s), "problem: couldn't switch to the ", want, " style");
		if (r->now != GUARD_STYLE_UNKNOWN)
		{
			scat(s, sizeof(s), ", so the ");
			scat(s, sizeof(s), style_name(r->now));
			scat(s, sizeof(s), " one stays");
		}
		return s;
	}
	if (r->failed || r->cpoff || r->list_stuck)
		return "problem: some files couldn't be moved (guard.log names them)";
	if (r->list == GUARD_LIST_DAMAGED)
		return "switched off: the guard list was damaged (its files are in sets/damaged)";
	if (r->swap == GUARD_SWAP_DONE)
	{
		join3(s, sizeof(s), "switched to the ", want, " style (");
		scat(s, sizeof(s), r->setting == GUARD_STYLE_LIGHT ? "Basic Light)" : "Basic Dark)");
		if (r->kept)
			scat(s, sizeof(s), others);
		return s;
	}
	if (r->restored)
	{
		scpy(s, sizeof(s), "switched back on for this firmware");
		if (r->setting != GUARD_STYLE_UNKNOWN && r->setting != r->now)
		{
			scat(s, sizeof(s), " in ");
			scat(s, sizeof(s), style_name(r->now));
			scat(s, sizeof(s), " (the ");
			scat(s, sizeof(s), want);
			scat(s, sizeof(s), " style isn't installed)");
		}
		if (r->kept)
			scat(s, sizeof(s), others);
		return s;
	}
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
	{
		if (r->kept)
			return "on, but other files are in some of its places";
		if (r->swap != GUARD_SWAP_MISSING)
			return "nothing to do";
		join3(s, sizeof(s), "on in ", style_name(r->now), ": the ");
		scat(s, sizeof(s), want);
		scat(s, sizeof(s), " style isn't installed");
		return s;
	}
	if (r->stored)
		return "problem: the set stored for this firmware couldn't be restored";
	return "no Clearpane list";
}
