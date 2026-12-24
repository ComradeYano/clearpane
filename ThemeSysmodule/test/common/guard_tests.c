// Added for Clearpane (2026-11-11): the boot guard's scenario tests. The same file runs in the CI's Linux build
// (test/host/) and on the console in the test app (Makefile.test), each in its own scratch folder; the console run
// checks the real SD card's behaviour (renames, folder listings, timestamps) and times a full move.
// 2026-12-23: two styles that follow System Settings > Themes: the swap, the power cut after every step of it or any one
// step failing, and Clearpane 1.0.0's lists and stored sets.
#include "guard_tests.h"
#include "guard.h"
#include "guard_cut.h"
#include "guard_fs.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#define CONTENTS "/atmosphere/contents"
#define QL CONTENTS "/0100000000001000"
#define MAX_PATHS 53
#define LINE 512
#define UNKNOWN GUARD_STYLE_UNKNOWN
#define DARK GUARD_STYLE_DARK
#define LIGHT GUARD_STYLE_LIGHT

static guard_tests_out g_out;
static guard_tests_clock g_clock;
static bool g_exhaustive;
static char g_fail[LINE];
static int N;                       // how many of P a scenario's theme has
static char P[MAX_PATHS][96];       // P[0]: the HOME Menu's version_hash.bin, then its layout archives, title by title
static bool g_old_dark;             // dark lists are version 1, as Clearpane 1.0.0 wrote them
static GuardFirmware FA, FB, FU, FT; // firmware A and B, one that couldn't be read, the test switch's
static GuardResult R;
static char g_text[16384];

typedef struct
{
	const char* tid;
	int n;
} Title;

// The full theme: 53 files
static const Title FULL[] = {
	{"0100000000001000", 14}, {"0100000000001001", 2}, {"0100000000001002", 4}, {"0100000000001003", 2},
	{"0100000000001004", 2},  {"0100000000001005", 2}, {"0100000000001006", 2}, {"0100000000001007", 2},
	{"0100000000001008", 6},  {"010000000000100C", 6}, {"010000000000100D", 2}, {"0100000000001012", 1},
	{"0100000000001013", 3},  {"0100000000001015", 2}, {"0100000000001048", 2},
};
// Parts only: 9 files
static const Title PARTS[] = {{"0100000000001000", 6}, {"0100000000001007", 1}, {"0100000000001013", 1}};
// The fewest that still have two titles: 3 files
static const Title TINY[] = {{"0100000000001000", 1}, {"0100000000001013", 1}};

// Someone else's file in a folder of every theme above
#define OTHER_FILE CONTENTS "/0100000000001013/romfs/lyt/Other.szs"

/* ---------------------------------------------------------------- power cuts (guard_cut.h) */

#define CUT_ERROR 0x01000010u

static int g_changes;          // guard.c's changes to the card since the last of the three below
static int g_cut_from = -1;    // the first one that fails, counted from 0; -1: none does
static int g_cut_to = INT_MAX; // the last one that fails

static void power_on(void)
{
	g_changes = 0;
	g_cut_from = -1;
}

// The power goes after n changes
static void cut_after(int n)
{
	g_changes = 0;
	g_cut_from = n;
	g_cut_to = INT_MAX;
}

// Only change number n fails
static void fail_only(int n)
{
	g_changes = 0;
	g_cut_from = n;
	g_cut_to = n;
}

static bool fails_now(void)
{
	const int n = g_changes++;
	return g_cut_from >= 0 && n >= g_cut_from && n <= g_cut_to;
}

uint32_t cut_rename_file(const char* from, const char* to)
{
	return fails_now() ? CUT_ERROR : gfs_rename_file(from, to);
}

uint32_t cut_rename_dir(const char* from, const char* to)
{
	return fails_now() ? CUT_ERROR : gfs_rename_dir(from, to);
}

uint32_t cut_delete_file(const char* path)
{
	return fails_now() ? CUT_ERROR : gfs_delete_file(path);
}

uint32_t cut_mkdir(const char* path)
{
	return fails_now() ? CUT_ERROR : gfs_mkdir(path);
}

uint32_t cut_rmdir(const char* path)
{
	return fails_now() ? CUT_ERROR : gfs_rmdir(path);
}

uint32_t cut_rmtree(const char* path)
{
	return fails_now() ? CUT_ERROR : gfs_rmtree(path);
}

/* ---------------------------------------------------------------- helpers */

static void cat(char* d, size_t cap, const char* s)
{
	const size_t a = strlen(d);
	size_t n = strlen(s);
	if (a + n >= cap)
		n = cap - a - 1;
	memcpy(d + a, s, n);
	d[a + n] = 0;
}

static void join(char* d, size_t cap, const char* a, const char* b)
{
	d[0] = 0;
	cat(d, cap, a);
	cat(d, cap, b);
}

static int other(int style)
{
	return style == LIGHT ? DARK : LIGHT;
}

// A path's stored copy: /config/clearpane/sets/<hash>-<style><path>; the set's own folder with ""
static void in_set(char* d, size_t cap, const GuardFirmware* f, int style, const char* path)
{
	join(d, cap, GUARD_SETS "/", f->hash);
	cat(d, cap, style == LIGHT ? "-light" : "-dark");
	cat(d, cap, path);
}

// The same in a set Clearpane 1.0.0's guard stored: sets/<hash><path>
static void in_old_set(char* d, size_t cap, const GuardFirmware* f, const char* path)
{
	join(d, cap, GUARD_SETS "/", f->hash);
	cat(d, cap, path);
}

// What a theme's file holds: its firmware, its style and its path
static void theme_text(char* d, size_t cap, const GuardFirmware* f, int style, const char* path)
{
	const char first[2] = {f->hash[0], 0};
	join(d, cap, first, style == LIGHT ? " light:" : " dark:");
	cat(d, cap, path);
}

// Notes the first failure of a scenario. line 0: a check that may fail, nothing is noted.
static bool fail_at(int line, const char* what, const char* path)
{
	if (line && !g_fail[0])
	{
		char n[16];
		snprintf(n, sizeof(n), "%d", line);
		join(g_fail, sizeof(g_fail), "line ", n);
		cat(g_fail, sizeof(g_fail), ": ");
		cat(g_fail, sizeof(g_fail), what);
		if (path)
		{
			cat(g_fail, sizeof(g_fail), " ");
			cat(g_fail, sizeof(g_fail), path);
		}
	}
	return false;
}

// Adds to a failure in which round of a loop it happened
static void fail_round(const char* what, int a, int b)
{
	char n[64];
	snprintf(n, sizeof(n), " %d, %d)", a, b);
	cat(g_fail, sizeof(g_fail), " (");
	cat(g_fail, sizeof(g_fail), what);
	cat(g_fail, sizeof(g_fail), n);
}

#define CHECK(cond, what)                                                                                             \
	do                                                                                                                \
	{                                                                                                                 \
		if (!(cond))                                                                                                  \
		{                                                                                                             \
			fail_at(__LINE__, what, NULL);                                                                            \
			return;                                                                                                   \
		}                                                                                                             \
	} while (0)

// For helpers that report their own failure
#define REQUIRE(call)                                                                                                 \
	do                                                                                                                \
	{                                                                                                                 \
		if (!(call))                                                                                                  \
			return;                                                                                                   \
	} while (0)

static char g_put_dir[GFS_PATH_MAX]; // the folder put() made last; boots and wipes forget it

static void put(const char* path, const void* data, size_t len)
{
	char buf[GFS_PATH_MAX];
	join(buf, sizeof(buf), path, "");
	char* slash = strrchr(buf, '/');
	*slash = 0;
	if (strcmp(buf, g_put_dir) != 0)
	{
		for (char* q = buf + 1; *q; q++)
			if (*q == '/')
			{
				*q = 0;
				gfs_mkdir(buf);
				*q = '/';
			}
		if (buf[0])
			gfs_mkdir(buf);
		join(g_put_dir, sizeof(g_put_dir), buf, "");
	}
	gfs_write(path, data, len);
}

static void put_text(const char* path, const char* text)
{
	put(path, text, strlen(text));
}

static bool has(const char* path)
{
	return gfs_type(path) == GFS_FILE;
}

static bool is_dir(const char* path)
{
	return gfs_type(path) == GFS_DIR;
}

static bool missing(const char* path)
{
	return gfs_type(path) == GFS_MISSING;
}

static bool holds(const char* path, const void* want, size_t n)
{
	static char buf[8192];
	size_t len = 0;
	if (gfs_read(path, buf, sizeof(buf), &len) != 0)
		return false;
	return len == n && memcmp(buf, want, n) == 0;
}

static bool holds_text(const char* path, const char* want)
{
	return holds(path, want, strlen(want));
}

static bool summary_is(const char* want)
{
	return strcmp(guard_summary(&R), want) == 0;
}

static bool summary_starts(const char* want)
{
	return strncmp(guard_summary(&R), want, strlen(want)) == 0;
}

/* ---------------------------------------------------------------- fixtures */

static void use_titles(const Title* titles, size_t count)
{
	N = 0;
	join(P[N++], sizeof(P[0]), QL, "/version_hash.bin");
	for (size_t t = 0; t < count; t++)
		for (int j = 1; j <= titles[t].n && N < MAX_PATHS; j++)
		{
			char name[32];
			snprintf(name, sizeof(name), "/romfs/lyt/Part%02d.szs", j);
			join(P[N], sizeof(P[0]), CONTENTS "/", titles[t].tid);
			cat(P[N], sizeof(P[0]), name);
			N++;
		}
}
#define USE(titles) use_titles(titles, sizeof(titles) / sizeof((titles)[0]))

static void fw_init(GuardFirmware* f, const char* hash, const char* display)
{
	memset(f, 0, sizeof(*f));
	f->known = true;
	join(f->hash, sizeof(f->hash), hash, "");
	memcpy(f->raw, f->hash, strlen(f->hash));
	join(f->display, sizeof(f->display), display, "");
}

// A list's text into g_text: optionally cut off before "end" or with Windows line ends, with extra lines before "end"
static void list_text(const GuardFirmware* f, const char* header, const char* style_line, const char* extra, bool with_end,
					  bool crlf)
{
	const char* nl = crlf ? "\r\n" : "\n";
	join(g_text, sizeof(g_text), header, nl);
	cat(g_text, sizeof(g_text), "hash ");
	cat(g_text, sizeof(g_text), f->hash);
	cat(g_text, sizeof(g_text), nl);
	cat(g_text, sizeof(g_text), "firmware ");
	cat(g_text, sizeof(g_text), f->display);
	cat(g_text, sizeof(g_text), nl);
	if (style_line)
	{
		cat(g_text, sizeof(g_text), style_line);
		cat(g_text, sizeof(g_text), nl);
	}
	for (int i = 0; i < N; i++)
	{
		cat(g_text, sizeof(g_text), P[i]);
		cat(g_text, sizeof(g_text), nl);
	}
	cat(g_text, sizeof(g_text), extra);
	if (with_end)
	{
		cat(g_text, sizeof(g_text), "end");
		cat(g_text, sizeof(g_text), nl);
	}
}

// The list Clearpane writes for a style
static void style_list_text(const GuardFirmware* f, int style, const char* extra, bool with_end, bool crlf)
{
	if (style == DARK && g_old_dark)
		list_text(f, "clearpane-guard 1", NULL, extra, with_end, crlf);
	else
		list_text(f, "clearpane-guard 2", style == LIGHT ? "style light" : "style dark", extra, with_end, crlf);
}

static void write_list(const char* where, const GuardFirmware* f, int style, const char* extra, bool with_end, bool crlf)
{
	style_list_text(f, style, extra, with_end, crlf);
	put_text(where, g_text);
}

static void put_theme(const char* prefix, const GuardFirmware* f, int style)
{
	char p[GFS_PATH_MAX], t[160];
	for (int i = 0; i < N; i++)
	{
		join(p, sizeof(p), prefix, P[i]);
		if (i == 0)
			put(p, f->raw, sizeof(f->raw));
		else
		{
			theme_text(t, sizeof(t), f, style, P[i]);
			put_text(p, t);
		}
	}
}

// A style's files and an active list, as Clearpane leaves them
static void install(const GuardFirmware* f, int style)
{
	put_theme("", f, style);
	put_text(QL "/fsmitm.flag", "");
	write_list(GUARD_LIST, f, style, "", true, false);
}

// The other style as Clearpane leaves it: files and list in a stored set
static void store(const GuardFirmware* f, int style)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	in_set(set, sizeof(set), f, style, "");
	put_theme(set, f, style);
	join(p, sizeof(p), set, "/guard.txt");
	write_list(p, f, style, "", true, false);
}

// Both styles installed, `active` in place, and someone else's file in a themed folder
static void both(const GuardFirmware* f, int active)
{
	install(f, active);
	store(f, other(active));
	put_text(OTHER_FILE, "other");
}

// Every file of f's theme in a style, under prefix ("" for their places in contents/), from index `from`
static bool theme_at(const char* prefix, const GuardFirmware* f, int style, int from, int line)
{
	char p[GFS_PATH_MAX], t[160];
	for (int i = from; i < N; i++)
	{
		bool ok;
		join(p, sizeof(p), prefix, P[i]);
		if (i == 0)
			ok = holds(p, f->raw, sizeof(f->raw));
		else
		{
			theme_text(t, sizeof(t), f, style, P[i]);
			ok = holds_text(p, t);
		}
		if (!ok)
			return fail_at(line, "missing or wrong:", p);
	}
	return true;
}

static bool none_at(const char* prefix, int line)
{
	char p[GFS_PATH_MAX];
	for (int i = 0; i < N; i++)
	{
		join(p, sizeof(p), prefix, P[i]);
		if (!missing(p))
			return fail_at(line, "should be gone:", p);
	}
	return true;
}

static bool list_at(const char* path, const GuardFirmware* f, int style, int line)
{
	style_list_text(f, style, "", true, false);
	return holds_text(path, g_text) || fail_at(line, "missing or another list:", path);
}

// A style in place: its files and the active list
static bool active_at(const GuardFirmware* f, int style, int line)
{
	return theme_at("", f, style, 0, line) && list_at(GUARD_LIST, f, style, line);
}

// A style's whole stored set: its files and its list
static bool stored_at(const GuardFirmware* f, int style, int line)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	in_set(set, sizeof(set), f, style, "");
	join(p, sizeof(p), set, "/guard.txt");
	return theme_at(set, f, style, 0, line) && list_at(p, f, style, line);
}

static bool set_gone(const GuardFirmware* f, int style, int line)
{
	char set[GFS_PATH_MAX];
	in_set(set, sizeof(set), f, style, "");
	return missing(set) || fail_at(line, "the emptied set should go:", set);
}

// What isn't on any list stays through everything
static bool others_stay(int line)
{
	return (has(QL "/fsmitm.flag") && holds_text(OTHER_FILE, "other")) || fail_at(line, "an unlisted file is gone", NULL);
}

// Where a boot on f has to end with both styles installed
static bool settled(const GuardFirmware* f, int style, int line)
{
	return active_at(f, style, line) && stored_at(f, other(style), line) && set_gone(f, style, line) && others_stay(line);
}

// Where a boot on another firmware has to end with both styles installed for f: both stored, no folder left behind
static bool both_stored(const GuardFirmware* f, int line)
{
	char dir[GFS_PATH_MAX];
	if (!missing(GUARD_LIST))
		return fail_at(line, "the list should be stored", NULL);
	if (!none_at("", line) || !stored_at(f, DARK, line) || !stored_at(f, LIGHT, line) || !others_stay(line))
		return false;
	for (int i = 1; i < N; i++)
	{
		join(dir, sizeof(dir), P[i], "");
		dir[strlen(CONTENTS) + 17] = 0; // /atmosphere/contents/<title>
		if (strcmp(dir, QL) == 0)
			cat(dir, sizeof(dir), "/romfs"); // the HOME Menu's folder stays for its fsmitm.flag
		else if (strncmp(dir, OTHER_FILE, strlen(dir)) == 0)
			continue;
		if (!missing(dir))
			return fail_at(line, "an empty folder stayed:", dir);
	}
	return true;
}

// Whatever step the power went at: the files in place are all the active list's style, and without a list there are none
static bool not_mixed(const GuardFirmware* f, int line)
{
	char t[160];
	int style = UNKNOWN;
	if (has(GUARD_LIST))
	{
		style = list_at(GUARD_LIST, f, DARK, 0) ? DARK : list_at(GUARD_LIST, f, LIGHT, 0) ? LIGHT : UNKNOWN;
		if (style == UNKNOWN)
			return fail_at(line, "the active list is neither style's", NULL);
	}
	for (int i = 0; i < N; i++)
	{
		if (missing(P[i]))
			continue;
		if (style == UNKNOWN)
			return fail_at(line, "in place without a list:", P[i]);
		theme_text(t, sizeof(t), f, style, P[i]);
		if (i > 0 && !holds_text(P[i], t))
			return fail_at(line, "the wrong style's file in place:", P[i]);
	}
	return true;
}

// As if a boot had been cut off: files [from, to) already in a stored set
static void move_to_set(const char* set, int from, int to)
{
	char p[GFS_PATH_MAX], t[160];
	size_t len = 0;
	for (int i = from; i < to; i++)
	{
		join(p, sizeof(p), set, P[i]);
		if (gfs_read(P[i], t, sizeof(t), &len) != 0)
			continue;
		put(p, t, len);
		gfs_delete_file(P[i]);
	}
}

static void boot(const GuardFirmware* f, int setting)
{
	GuardFirmware fw = *f;
	fw.style = setting;
	g_put_dir[0] = 0;
	glog_reset();
	guard_run(&fw, &R);
}

// With System Settings > Themes on Basic Dark
static void run(const GuardFirmware* f)
{
	boot(f, DARK);
}

static void wipe(void)
{
	g_put_dir[0] = 0;
	gfs_rmtree("/");
	gfs_mkdir("/");
}

/* ---------------------------------------------------------------- scenarios: one style, the firmware changes */

static void s_nothing(void)
{
	run(&FA);
	CHECK(R.list == GUARD_LIST_NONE, "the list should be none");
	CHECK(R.stock == STOCK_NO_THEME, "the HOME Menu check should find no theme");
	CHECK(missing(GUARD_DIR), "nothing should be created");
	CHECK(summary_is("no Clearpane list"), "summary");
}

static void s_same_firmware(void)
{
	install(&FA, DARK);
	put_text(CONTENTS "/0100000000001008/romfs/lyt/Other.szs", "other");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.listed == N, "the list should match");
	CHECK(R.stock == STOCK_SKIPPED, "the HOME Menu check should be skipped");
	CHECK(R.moved_aside == 0 && R.restored == 0 && R.failed == 0 && R.swap == GUARD_SWAP_NONE, "nothing should move");
	CHECK(R.now == DARK && R.setting == DARK && R.list_style == DARK, "dark should be in place");
	CHECK(g_changes == 0, "a normal boot should change nothing on the card");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_SETS), "no stored sets");
	CHECK(summary_is("nothing to do"), "summary");
}

static void s_other_firmware(void)
{
	char set[GFS_PATH_MAX];
	install(&FA, DARK);
	put_text(CONTENTS "/0100000000001008/romfs/lyt/Other.szs", "other");
	run(&FB);
	in_set(set, sizeof(set), &FA, DARK, "");
	CHECK(R.list == GUARD_LIST_OTHER, "the list should be another firmware's");
	CHECK(R.moved_aside == N && R.failed == 0 && R.cpoff == 0 && !R.list_stuck, "every file should move aside");
	CHECK(R.now == UNKNOWN, "nothing should be in place");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_LIST), "the list should follow its files");
	CHECK(holds_text(CONTENTS "/0100000000001008/romfs/lyt/Other.szs", "other"), "another file in a themed folder stays");
	CHECK(has(QL "/fsmitm.flag"), "unlisted files stay");
	CHECK(missing(CONTENTS "/0100000000001001"), "a title folder left empty goes");
	CHECK(missing(QL "/romfs") && is_dir(QL), "the HOME Menu's empty romfs goes, its folder stays");
	CHECK(is_dir(CONTENTS "/0100000000001008/romfs/lyt"), "a folder with another file in it stays");
	CHECK(R.stock == STOCK_NO_THEME, "the HOME Menu check should then find no theme");
	CHECK(summary_is("switched off: made for 21.0.0, this console runs 21.1.0"), "summary");
	run(&FB);
	CHECK(R.list == GUARD_LIST_NONE && R.moved_aside == 0 && R.restored == 0, "the next boot changes nothing");
	REQUIRE(theme_at(set, &FA, DARK, 0, __LINE__));
}

static void s_back(void)
{
	install(&FA, DARK);
	run(&FB);
	run(&FA);
	CHECK(R.stored == 1 && R.restored == N && R.kept == 0 && R.failed == 0, "every file should come back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_SETS), "the emptied set should go");
	CHECK(R.now == DARK && summary_is("switched back on for this firmware"), "summary");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.moved_aside == 0 && R.restored == 0, "then nothing to do");
}

static void s_cut_aside_then_other(void)
{
	char set[GFS_PATH_MAX];
	install(&FA, DARK);
	in_set(set, sizeof(set), &FA, DARK, "");
	move_to_set(set, 1, 21);
	run(&FB);
	CHECK(R.moved_aside == N - 20 && R.failed == 0, "the rest should move");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_LIST), "the list should follow");
}

static void s_cut_aside_then_same(void)
{
	char set[GFS_PATH_MAX];
	install(&FA, DARK);
	in_set(set, sizeof(set), &FA, DARK, "");
	move_to_set(set, 1, 21);
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.restored == 20 && R.moved_aside == 0, "the moved files should come back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_SETS), "the emptied set should go");
}

static void s_cut_restore_then_other(void)
{
	char set[GFS_PATH_MAX];
	install(&FA, DARK);
	in_set(set, sizeof(set), &FA, DARK, "");
	move_to_set(set, 0, 33); // the list is back, 20 files are, 33 are still stored
	run(&FB);
	CHECK(R.list == GUARD_LIST_OTHER && R.moved_aside == N - 33, "the files already back should go again");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_LIST), "the list should follow");
}

static void s_restore_keeps_others(void)
{
	char p[GFS_PATH_MAX], t[160];
	install(&FA, DARK);
	run(&FB);
	put_text(P[33], "someone else's");
	run(&FA);
	CHECK(R.restored == N - 1 && R.kept == 1, "one file should be kept in its place");
	CHECK(holds_text(P[33], "someone else's"), "the other file should stay");
	in_set(p, sizeof(p), &FA, DARK, P[33]);
	theme_text(t, sizeof(t), &FA, DARK, P[33]);
	CHECK(holds_text(p, t), "ours should stay stored");
	CHECK(has(GUARD_LIST), "the list should be active");
	CHECK(summary_is("switched back on for this firmware, but other files are in some of its places"), "summary");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.kept == 1 && R.restored == 0, "the next boot should keep it too");
	CHECK(summary_is("on, but other files are in some of its places"), "summary of the next boot");
}

static void s_replaces_stored_copy(void)
{
	char p[GFS_PATH_MAX];
	install(&FA, DARK);
	in_set(p, sizeof(p), &FA, DARK, P[40]);
	put_text(p, "stale");
	run(&FB);
	CHECK(R.moved_aside == N && R.replaced == 1, "the stale copy should be replaced");
	REQUIRE(stored_at(&FA, DARK, __LINE__));
}

static void s_damaged_list(void)
{
	install(&FA, DARK);
	write_list(GUARD_LIST, &FA, DARK, "", false, false); // no "end": cut off
	run(&FA);
	CHECK(R.list == GUARD_LIST_DAMAGED, "the list should count as damaged");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(theme_at(GUARD_SETS "/" GUARD_DAMAGED, &FA, DARK, 0, __LINE__));
	CHECK(has(GUARD_SETS "/" GUARD_DAMAGED "/guard.txt") && missing(GUARD_LIST), "the list should follow");
	CHECK(R.restored == 0, "nothing should come back");
	CHECK(summary_starts("switched off: the guard list was damaged"), "summary");
}

static void s_unsafe_paths(void)
{
	install(&FA, DARK);
	put_text("/Nintendo/save.bin", "keep");
	put_text(CONTENTS "/00FF007468656D65/exefs.nsp", "module");
	put_text(QL "/x.bin", "x");
	write_list(GUARD_LIST, &FA, DARK,
			   "/Nintendo/save.bin\n" CONTENTS "/00ff007468656d65/exefs.nsp\n" QL "/romfs/../x.bin\n" QL "//x.bin\n" QL
			   "/./x.bin\n" CONTENTS "/01000000000010/x.bin\n",
			   true, false);
	run(&FA);
	CHECK(R.list == GUARD_LIST_DAMAGED && R.listed == N, "unsafe lines should make the list damaged");
	CHECK(holds_text("/Nintendo/save.bin", "keep"), "a file outside contents/ should stay");
	CHECK(holds_text(CONTENTS "/00FF007468656D65/exefs.nsp", "module"), "the module's own folder should stay");
	CHECK(holds_text(QL "/x.bin", "x"), "a path with .. should stay");
	REQUIRE(theme_at(GUARD_SETS "/" GUARD_DAMAGED, &FA, DARK, 0, __LINE__));
}

static void s_test_switch(void)
{
	install(&FA, DARK);
	put_text(GUARD_SWITCH, "");
	run(&FA);
	CHECK(R.test_switch && R.list == GUARD_LIST_OTHER && R.moved_aside == N, "the switch should act as another firmware");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
	CHECK(summary_is("switched off by the test switch"), "summary");
	gfs_delete_file(GUARD_SWITCH);
	run(&FA);
	CHECK(!R.test_switch && R.restored == N, "switching it off should bring the theme back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
}

static void s_unknown_firmware(void)
{
	install(&FA, DARK);
	run(&FU);
	CHECK(R.list == GUARD_LIST_OTHER && R.moved_aside == N, "an unknown firmware should move the set aside");
	run(&FU);
	CHECK(R.restored == 0 && R.stored == 0, "and not bring it back");
}

static void s_crlf(void)
{
	install(&FA, DARK);
	write_list(GUARD_LIST, &FA, DARK, "", true, true);
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.listed == N, "a list with CR LF line ends should still match");
	write_list(GUARD_LIST, &FA, LIGHT, "", true, true);
	boot(&FA, LIGHT);
	CHECK(R.list == GUARD_LIST_MATCH && R.now == LIGHT && R.swap == GUARD_SWAP_NONE, "and so should its style");
}

static void s_damaged_stored_list(void)
{
	char p[GFS_PATH_MAX];
	install(&FA, DARK);
	run(&FB);
	in_set(p, sizeof(p), &FA, DARK, "/guard.txt");
	write_list(p, &FA, DARK, "", false, false);
	run(&FA);
	CHECK(R.stored == 1 && R.restored == 0, "a stored set with a damaged list should stay stored");
	REQUIRE(none_at("", __LINE__));
	CHECK(missing(GUARD_LIST), "no active list");
	CHECK(summary_starts("problem"), "summary");
}

static void s_two_firmwares(void)
{
	install(&FA, DARK);
	run(&FB);
	install(&FB, DARK);
	run(&FA);
	CHECK(R.list == GUARD_LIST_OTHER && R.moved_aside == N && R.restored == N, "B's set should go aside and A's come back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	REQUIRE(stored_at(&FB, DARK, __LINE__));
	run(&FB);
	CHECK(R.moved_aside == N && R.restored == N, "and the other way round");
	REQUIRE(active_at(&FB, DARK, __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
}

static void s_cpoff(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	install(&FA, DARK);
	in_set(set, sizeof(set), &FA, DARK, "");
	put_text(set, "a file where the set's folder would go");
	run(&FB);
	CHECK(R.cpoff == N && R.failed == 0 && R.list_stuck, "every file should be renamed in place, the list stays");
	for (int i = 0; i < N; i++)
	{
		join(p, sizeof(p), P[i], ".cpoff");
		if (!missing(P[i]) || !has(p))
		{
			fail_at(__LINE__, "should be renamed in place:", P[i]);
			return;
		}
	}
	CHECK(R.stock == STOCK_SKIPPED && is_dir(QL), "the HOME Menu check should leave our folder alone");
	CHECK(summary_starts("problem"), "summary");
	run(&FB);
	CHECK(R.cpoff == 0 && R.moved_aside == 0 && R.failed == 0, "the next boot should have nothing more to move");
}

/* ---------------------------------------------------------------- scenarios: NXThemes Installer's check */

static void s_stock_same(void)
{
	put(QL "/version_hash.bin", FA.raw, sizeof(FA.raw));
	put_text(QL "/romfs/lyt/X.szs", "x");
	run(&FA);
	CHECK(R.stock == STOCK_SAME, "same firmware: nothing to do");
	CHECK(holds_text(QL "/romfs/lyt/X.szs", "x"), "the theme should stay");
}

static void s_stock_backup_restore(void)
{
	char bak[GFS_PATH_MAX], p[GFS_PATH_MAX];
	join(bak, sizeof(bak), QL "/bak_", FA.hash);
	put(QL "/version_hash.bin", FA.raw, sizeof(FA.raw));
	put_text(QL "/romfs/lyt/X.szs", "x");
	run(&FB);
	CHECK(R.stock == STOCK_BACKED_UP, "another firmware: backed up");
	join(p, sizeof(p), bak, "/lyt/X.szs");
	CHECK(holds_text(p, "x"), "the theme should be in bak_<hash>");
	join(p, sizeof(p), bak, "/old_version_hash.bin");
	CHECK(holds(p, FA.raw, sizeof(FA.raw)), "with its old_version_hash.bin");
	CHECK(missing(QL "/romfs") && missing(QL "/version_hash.bin"), "and gone from romfs");
	run(&FA);
	CHECK(R.stock == STOCK_RESTORED, "back on its firmware: restored");
	CHECK(holds_text(QL "/romfs/lyt/X.szs", "x") && holds(QL "/version_hash.bin", FA.raw, sizeof(FA.raw)),
		  "the theme should be back");
	CHECK(missing(bak), "and the backup folder gone");
}

static void s_stock_no_version(void)
{
	put_text(QL "/romfs/lyt/X.szs", "x");
	run(&FA);
	CHECK(R.stock == STOCK_DELETED && missing(QL), "a romfs without version_hash.bin is deleted (stock rule)");
}

static void s_stock_force_delete(void)
{
	put(QL "/version_hash.bin", FA.raw, sizeof(FA.raw));
	put_text(QL "/romfs/lyt/X.szs", "x");
	put_text("/config/themes/force_delete", "");
	run(&FA);
	CHECK(R.stock == STOCK_FORCE_DELETED && missing(QL) && missing("/config/themes/force_delete"),
		  "force_delete should delete the HOME Menu folder");
}

static void s_stock_skipped(void)
{
	install(&FA, DARK);
	gfs_delete_file(P[0]); // without version_hash.bin the stock rule would delete the folder
	put_text("/config/themes/force_delete", "");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.stock == STOCK_SKIPPED, "the HOME Menu check should be skipped");
	REQUIRE(theme_at("", &FA, DARK, 1, __LINE__));
	CHECK(has("/config/themes/force_delete"), "force_delete should wait for a boot without a Clearpane list");
}

static void s_nxthemes_other_firmware(void)
{
	char bak[GFS_PATH_MAX];
	join(bak, sizeof(bak), QL "/bak_", FB.hash);
	install(&FA, DARK);
	run(&FB);
	// On firmware B (the other MMC) NXThemes Installer installs a HOME Menu theme
	put(QL "/version_hash.bin", FB.raw, sizeof(FB.raw));
	put_text(P[3], "nxthemes B");
	run(&FA);
	CHECK(R.stock == STOCK_BACKED_UP && R.restored == N && R.kept == 0, "on A: that theme backed up the stock way, ours back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	run(&FB);
	CHECK(R.moved_aside == N && R.stock == STOCK_RESTORED, "on B: ours aside, that theme restored the stock way");
	CHECK(holds_text(P[3], "nxthemes B") && holds(QL "/version_hash.bin", FB.raw, sizeof(FB.raw)),
		  "B's theme should be back");
	REQUIRE(stored_at(&FA, DARK, __LINE__));
	CHECK(missing(bak), "B's backup folder should be gone");
}

/* ---------------------------------------------------------------- scenarios: two styles */

static void s_switch(void)
{
	both(&FA, DARK);
	put_text("/config/themes/force_delete", "");
	run(&FA);
	CHECK(R.swap == GUARD_SWAP_NONE && g_changes == 0, "Basic Dark with dark in place: nothing to do");
	boot(&FA, LIGHT);
	CHECK(R.swap == GUARD_SWAP_DONE && R.moved_aside == N && R.restored == N && R.kept == 0 && R.failed == 0,
		  "Basic Light: dark should go and light come in");
	CHECK(R.setting == LIGHT && R.list_style == DARK && R.now == LIGHT, "from dark to light");
	CHECK(R.stock == STOCK_SKIPPED, "the HOME Menu check shouldn't run in between");
	CHECK(summary_is("switched to the light style (Basic Light)"), "summary");
	REQUIRE(settled(&FA, LIGHT, __LINE__));
	power_on();
	boot(&FA, LIGHT);
	CHECK(R.swap == GUARD_SWAP_NONE && g_changes == 0 && summary_is("nothing to do"), "then nothing to do");
	boot(&FA, DARK);
	CHECK(R.swap == GUARD_SWAP_DONE && summary_is("switched to the dark style (Basic Dark)"), "and back");
	REQUIRE(settled(&FA, DARK, __LINE__));
	CHECK(has("/config/themes/force_delete"), "force_delete should wait for a boot without a Clearpane list");
}

static void s_not_installed(void)
{
	install(&FA, DARK);
	boot(&FA, LIGHT);
	CHECK(R.swap == GUARD_SWAP_MISSING && R.now == DARK && g_changes == 0, "without a light set nothing should move");
	CHECK(summary_is("on in dark: the light style isn't installed"), "summary");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	wipe();
	g_old_dark = true; // Clearpane 1.0.0's install under this guard
	install(&FA, DARK);
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.list_style == DARK && summary_is("nothing to do"), "a version 1 list is dark");
	boot(&FA, LIGHT);
	CHECK(R.swap == GUARD_SWAP_MISSING && g_changes == 0, "and stays under Basic Light");
	REQUIRE(active_at(&FA, DARK, __LINE__));
}

static void s_setting_unknown(void)
{
	both(&FA, LIGHT);
	boot(&FA, UNKNOWN);
	CHECK(R.swap == GUARD_SWAP_NONE && R.now == LIGHT && g_changes == 0, "an unreadable setting should change nothing");
	boot(&FA, 7);
	CHECK(R.setting == UNKNOWN && R.swap == GUARD_SWAP_NONE && g_changes == 0, "nor a value that isn't a style");
	REQUIRE(settled(&FA, LIGHT, __LINE__));
	boot(&FB, UNKNOWN);
	REQUIRE(both_stored(&FA, __LINE__));
	boot(&FA, UNKNOWN);
	CHECK(summary_is("switched back on for this firmware"), "summary");
	REQUIRE(settled(&FA, DARK, __LINE__));
}

static void s_firmware_both_styles(void)
{
	both(&FA, DARK);
	boot(&FB, LIGHT);
	REQUIRE(both_stored(&FA, __LINE__));
	CHECK(R.now == UNKNOWN && summary_starts("switched off: made for 21.0.0"), "summary on the other firmware");
	boot(&FA, LIGHT);
	CHECK(R.restored == N && R.moved_aside == 0 && R.swap == GUARD_SWAP_NONE, "back with Basic Light: light comes in directly");
	CHECK(summary_is("switched back on for this firmware"), "summary");
	REQUIRE(settled(&FA, LIGHT, __LINE__));
}

static void s_restores_what_there_is(void)
{
	install(&FA, DARK);
	boot(&FB, DARK);
	boot(&FA, LIGHT);
	CHECK(R.restored == N && R.now == DARK, "with only a dark set, dark should come back under Basic Light");
	CHECK(summary_is("switched back on for this firmware in dark (the light style isn't installed)"), "summary");
	REQUIRE(active_at(&FA, DARK, __LINE__));
}

static void s_two_firmwares_both_styles(void)
{
	both(&FA, DARK);
	boot(&FB, DARK);
	both(&FB, LIGHT);
	boot(&FA, LIGHT);
	REQUIRE(active_at(&FA, LIGHT, __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
	REQUIRE(stored_at(&FB, LIGHT, __LINE__));
	REQUIRE(stored_at(&FB, DARK, __LINE__));
	boot(&FB, DARK);
	REQUIRE(active_at(&FB, DARK, __LINE__));
	REQUIRE(stored_at(&FB, LIGHT, __LINE__));
	REQUIRE(stored_at(&FA, LIGHT, __LINE__));
	REQUIRE(stored_at(&FA, DARK, __LINE__));
}

static void s_switch_and_test_switch(void)
{
	both(&FT, DARK); // as Clearpane installs while the test switch is on
	put_text(GUARD_SWITCH, "");
	boot(&FA, LIGHT);
	CHECK(R.test_switch && R.setting == LIGHT && R.swap == GUARD_SWAP_DONE, "the switch pretends a firmware, not a setting");
	REQUIRE(settled(&FT, LIGHT, __LINE__));
}

// A stored set whose list can't be trusted is left alone, and the style in place stays
static void s_bad_light_set(void)
{
	char p[GFS_PATH_MAX];
	for (int k = 0; k < 3; k++)
	{
		wipe();
		both(&FA, DARK);
		in_set(p, sizeof(p), &FA, LIGHT, "/guard.txt");
		if (k == 0)
			write_list(p, &FA, LIGHT, "", false, false); // cut off
		else if (k == 1)
			write_list(p, &FB, LIGHT, "", true, false); // another firmware's
		else
			write_list(p, &FA, DARK, "", true, false); // the other style's
		power_on();
		boot(&FA, LIGHT);
		if (R.swap != GUARD_SWAP_FAILED || R.now != DARK || g_changes != 0 ||
			!summary_is("problem: couldn't switch to the light style, so the dark one stays"))
			fail_at(__LINE__, "nothing should move for a stored set with a bad list", NULL);
		else
			active_at(&FA, DARK, __LINE__);
		if (g_fail[0])
		{
			fail_round("list", k, 0);
			return;
		}
	}
}

static void s_bad_style_line(void)
{
	static const char* const LINES[] = {"style blue", "style", "style ", "Style light", "style light dark", NULL};
	for (int k = 0; k < 6; k++)
	{
		wipe();
		both(&FA, DARK);
		list_text(&FA, "clearpane-guard 2", LINES[k], "", true, false);
		put_text(GUARD_LIST, g_text);
		boot(&FA, LIGHT);
		if (R.list != GUARD_LIST_DAMAGED || R.listed != N)
			fail_at(__LINE__, "a list without a good style line should count as damaged, with every path", NULL);
		else if (theme_at(GUARD_SETS "/" GUARD_DAMAGED, &FA, DARK, 0, __LINE__))
			active_at(&FA, LIGHT, __LINE__); // the good set stored for this firmware and setting comes in
		if (g_fail[0])
		{
			fail_round("style line", k, 0);
			return;
		}
	}
	wipe();
	install(&FA, DARK);
	list_text(&FA, "clearpane-guard 1", "style light", "", true, false); // a style line in a version 1 list
	put_text(GUARD_LIST, g_text);
	boot(&FA, LIGHT);
	CHECK(R.list == GUARD_LIST_DAMAGED && R.listed == N, "version 1 has no style line");
	wipe();
	install(&FA, DARK);
	list_text(&FA, "clearpane-guard 3", "style dark", "", true, false); // a later version's
	put_text(GUARD_LIST, g_text);
	boot(&FA, DARK);
	CHECK(R.list == GUARD_LIST_DAMAGED && R.listed == N, "an unknown version should count as damaged");
	REQUIRE(none_at("", __LINE__));
}

static void s_switch_keeps_others(void)
{
	char p[GFS_PATH_MAX], t[160];
	// The light style has one file more than the dark one, and someone else's file is in its place
	N--;
	install(&FA, DARK);
	N++;
	store(&FA, LIGHT);
	const char* const extra = P[N - 1];
	put_text(extra, "someone else's");
	boot(&FA, LIGHT);
	CHECK(R.swap == GUARD_SWAP_DONE && R.kept == 1 && R.restored == N - 1, "one file should be kept in its place");
	CHECK(summary_is("switched to the light style (Basic Light), but other files are in some of its places"), "summary");
	CHECK(holds_text(extra, "someone else's"), "the other file should stay");
	in_set(p, sizeof(p), &FA, LIGHT, extra);
	theme_text(t, sizeof(t), &FA, LIGHT, extra);
	CHECK(holds_text(p, t), "ours should stay stored");
	// A file another tool put in one of our places belongs to the style that was in place, and comes back with it
	wipe();
	both(&FA, DARK);
	put_text(P[3], "nxthemes");
	boot(&FA, LIGHT);
	REQUIRE(active_at(&FA, LIGHT, __LINE__));
	boot(&FA, DARK);
	CHECK(R.swap == GUARD_SWAP_DONE && holds_text(P[3], "nxthemes"), "another tool's file should come back with its style");
	REQUIRE(stored_at(&FA, LIGHT, __LINE__));
}

// Something is in the way in the dark style's own set: dark can't make room, so it all goes back
static void s_no_room(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	in_set(set, sizeof(set), &FA, DARK, "");
	for (int k = 0; k < 3; k++)
	{
		wipe();
		both(&FA, DARK);
		if (k == 0)
			put_text(set, "a file where the set's folder would go");
		else
		{
			join(p, sizeof(p), set, k == 1 ? P[N / 2] : "/guard.txt"); // a folder where a file or the list would go
			cat(p, sizeof(p), "/x");
			put_text(p, "x");
		}
		boot(&FA, LIGHT);
		if (R.swap != GUARD_SWAP_FAILED || R.now != DARK || R.cpoff || R.failed ||
			!summary_is("problem: couldn't switch to the light style, so the dark one stays"))
			fail_at(__LINE__, "the switch should be given up", NULL);
		else if (active_at(&FA, DARK, __LINE__) && stored_at(&FA, LIGHT, __LINE__) && others_stay(__LINE__))
		{
			gfs_rmtree(set);
			if (k == 0)
				gfs_delete_file(set);
			boot(&FA, LIGHT);
			settled(&FA, LIGHT, __LINE__);
		}
		if (g_fail[0])
		{
			fail_round("obstacle", k, 0);
			return;
		}
	}
}

/* ---------------------------------------------------------------- scenarios: Clearpane 1.0.0's lists and sets */

static void s_old_set(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	g_old_dark = true;
	in_old_set(set, sizeof(set), &FA, "");
	in_old_set(p, sizeof(p), &FA, "/guard.txt");
	// Stored by 1.0.0's guard on another firmware, then back on its own
	put_theme(set, &FA, DARK);
	write_list(p, &FA, DARK, "", true, false);
	boot(&FA, DARK);
	CHECK(R.restored == N && summary_is("switched back on for this firmware"), "a set 1.0.0 stored should come back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_SETS), "and its folder go");
	wipe();
	put_theme(set, &FA, DARK);
	write_list(p, &FA, DARK, "", true, false);
	boot(&FA, LIGHT);
	CHECK(R.now == DARK && summary_is("switched back on for this firmware in dark (the light style isn't installed)"),
		  "under Basic Light too");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	// On another firmware it stays where it is
	wipe();
	put_theme(set, &FA, DARK);
	write_list(p, &FA, DARK, "", true, false);
	boot(&FB, DARK);
	REQUIRE(theme_at(set, &FA, DARK, 0, __LINE__));
	REQUIRE(none_at("", __LINE__));
}

static void s_old_set_cut(void)
{
	char set[GFS_PATH_MAX];
	g_old_dark = true;
	in_old_set(set, sizeof(set), &FA, "");
	// 1.0.0's guard was cut off with 20 files in its set; this one finishes the job
	install(&FA, DARK);
	move_to_set(set, 1, 21);
	boot(&FA, DARK);
	CHECK(R.restored == 20, "the 20 files should come back");
	REQUIRE(active_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_SETS), "the emptied set should go");
	// The same with a light set and Basic Light: the dark files are in two folders until dark comes back
	wipe();
	both(&FA, DARK);
	move_to_set(set, 1, 21);
	boot(&FA, LIGHT);
	CHECK(R.swap == GUARD_SWAP_DONE && R.moved_aside == N - 20, "the rest of dark should go, light come in");
	REQUIRE(active_at(&FA, LIGHT, __LINE__));
	boot(&FA, DARK);
	REQUIRE(settled(&FA, DARK, __LINE__));
	CHECK(missing(set), "1.0.0's folder should be gone");
	// And on another firmware, then back
	wipe();
	install(&FA, DARK);
	move_to_set(set, 1, 21);
	boot(&FB, DARK);
	REQUIRE(none_at("", __LINE__));
	boot(&FA, DARK);
	REQUIRE(active_at(&FA, DARK, __LINE__));
	CHECK(missing(GUARD_SETS), "both emptied sets should go");
}

/* ---------------------------------------------------------------- scenarios: every step cut off or failing */

// The boot that follows a cut one, by number
enum
{
	NEXT_SAME,     // the theme's own firmware, the same setting
	NEXT_CHANGED,  // its own firmware, the other setting
	NEXT_FIRMWARE, // another firmware
	NEXTS,
};

// That boot, and whether it ends where it should
static bool next_boot(int next, int setting, int line)
{
	if (next == NEXT_FIRMWARE)
	{
		boot(&FB, setting);
		return both_stored(&FA, line);
	}
	const int s = next == NEXT_SAME ? setting : other(setting);
	boot(&FA, s);
	return settled(&FA, s, line);
}

// Cuts the power after each step (or every stride-th) of a boot, then boots again and checks that it all ends well.
// swap: from one style to the other; else to another firmware (away) or back from it.
static void cut_everywhere(bool swap, bool away, int stride)
{
	for (int from = DARK; from <= LIGHT; from++)
	{
		const int setting = swap ? other(from) : from;
		const GuardFirmware* const f = !swap && away ? &FB : &FA;
		int steps = -1; // how many the whole boot takes: the first round finds out
		for (int n = -1; n <= steps; n = n < 0 ? 0 : n + stride)
			for (int next = 0; next < NEXTS; next++)
			{
				if (n < 0 ? next > 0 : (stride > 1 && next != (n / stride) % NEXTS))
					continue; // with a sample of the steps, one kind of next boot after each
				wipe();
				power_on();
				both(&FA, from);
				if (!swap && !away)
					boot(&FB, from);
				bool ok;
				if (n < 0)
				{
					power_on();
					boot(f, setting);
					steps = g_changes;
					ok = f == &FB ? both_stored(&FA, __LINE__) : settled(&FA, setting, __LINE__);
				}
				else
				{
					cut_after(n);
					boot(f, setting);
					power_on();
					ok = not_mixed(&FA, __LINE__) && next_boot(next, setting, __LINE__);
				}
				if (!ok)
				{
					fail_round(from == DARK ? "from dark; cut after, next boot" : "from light; cut after, next boot", n,
							   next);
					return;
				}
			}
	}
}

static void s_cut_switch(void)
{
	USE(PARTS);
	cut_everywhere(true, false, g_exhaustive ? 1 : 7);
}

static void s_cut_switch_old_list(void)
{
	USE(PARTS);
	g_old_dark = true;
	cut_everywhere(true, false, g_exhaustive ? 1 : 17);
}

static void s_cut_switch_full(void)
{
	cut_everywhere(true, false, g_exhaustive ? 7 : 211);
}

static void s_cut_firmware(void)
{
	USE(PARTS);
	cut_everywhere(false, true, g_exhaustive ? 1 : 11);
	if (!g_fail[0])
		cut_everywhere(false, false, g_exhaustive ? 1 : 11);
}

// The power goes during a switch, and again during the boot that finishes it
static void s_cut_twice(void)
{
	USE(TINY);
	const int stride = g_exhaustive ? 1 : 23, second_stride = g_exhaustive ? 4 : 29;
	for (int from = DARK; from <= LIGHT; from++)
	{
		const int to = other(from);
		wipe();
		power_on();
		both(&FA, from);
		boot(&FA, to);
		const int steps = g_changes;
		for (int n = 0; n <= steps; n += stride)
			for (int second = DARK; second <= LIGHT; second++)
				for (int m = n % second_stride;; m += second_stride)
				{
					wipe();
					both(&FA, from);
					cut_after(n);
					boot(&FA, to);
					cut_after(m);
					boot(&FA, second);
					const bool was_cut = g_changes > m;
					power_on();
					if (!not_mixed(&FA, __LINE__) || !next_boot(NEXT_SAME, second, __LINE__))
					{
						fail_round(second == DARK ? "then to dark; cuts after" : "then to light; cuts after", n, m);
						return;
					}
					if (!was_cut)
						break;
				}
	}
}

// Any one step of a switch fails, the others work: never a mix, the summary says what's in place, the next boot
// finishes
static void s_one_step_fails(void)
{
	USE(PARTS);
	const int stride = g_exhaustive ? 1 : 9;
	for (int from = DARK; from <= LIGHT; from++)
	{
		const int to = other(from);
		wipe();
		power_on();
		both(&FA, from);
		boot(&FA, to);
		const int steps = g_changes;
		for (int n = 0; n < steps; n += stride)
		{
			wipe();
			both(&FA, from);
			fail_only(n);
			boot(&FA, to);
			power_on();
			bool ok = not_mixed(&FA, __LINE__);
			if (ok && summary_starts("switched to"))
				ok = R.now == to && active_at(&FA, to, __LINE__);
			else if (ok && summary_starts("problem: couldn't switch"))
				ok = R.now == from && active_at(&FA, from, __LINE__) && stored_at(&FA, to, __LINE__);
			else if (ok && summary_starts("problem: some files"))
				ok = R.now == to && R.failed == 1 && list_at(GUARD_LIST, &FA, to, __LINE__);
			else if (ok)
				ok = fail_at(__LINE__, "unexpected summary:", guard_summary(&R));
			if (!ok)
				fail_at(__LINE__, "the summary doesn't fit:", guard_summary(&R));
			if (!ok || !next_boot(NEXT_SAME, to, __LINE__))
			{
				fail_round(from == DARK ? "from dark; step" : "from light; step", n, steps);
				return;
			}
		}
	}
}

/* ---------------------------------------------------------------- timing */

static void s_timing(void)
{
	char line[LINE];
	install(&FA, DARK);
	const uint64_t t0 = g_clock();
	run(&FB);
	const uint64_t t1 = g_clock();
	run(&FA);
	const uint64_t t2 = g_clock();
	CHECK(R.restored == N, "the round trip should bring every file back");
	snprintf(line, sizeof(line), "  timing: %d files moved aside in %u ms, back in %u ms", N, (unsigned)(t1 - t0),
			 (unsigned)(t2 - t1));
	g_out(line);
	wipe();
	both(&FA, DARK);
	const uint64_t t3 = g_clock();
	boot(&FA, LIGHT);
	const uint64_t t4 = g_clock();
	boot(&FA, DARK);
	const uint64_t t5 = g_clock();
	boot(&FA, DARK);
	const uint64_t t6 = g_clock();
	REQUIRE(settled(&FA, DARK, __LINE__));
	snprintf(line, sizeof(line), "  timing: dark to light in %u ms, light to dark in %u ms, a normal boot's check %u ms",
			 (unsigned)(t4 - t3), (unsigned)(t5 - t4), (unsigned)(t6 - t5));
	g_out(line);
}

/* ---------------------------------------------------------------- runner */

typedef struct
{
	const char* name;
	void (*fn)(void);
} Scenario;

static const Scenario SCENARIOS[] = {
	{"nothing installed", s_nothing},
	{"same firmware: nothing to do", s_same_firmware},
	{"another firmware: moved aside", s_other_firmware},
	{"back on its firmware: moved back", s_back},
	{"move aside cut off, then another firmware", s_cut_aside_then_other},
	{"move aside cut off, then its own firmware", s_cut_aside_then_same},
	{"move back cut off, then another firmware", s_cut_restore_then_other},
	{"moving back keeps another file in its place", s_restore_keeps_others},
	{"moving aside replaces an older stored copy", s_replaces_stored_copy},
	{"damaged list", s_damaged_list},
	{"unsafe paths in the list", s_unsafe_paths},
	{"test switch", s_test_switch},
	{"firmware unknown", s_unknown_firmware},
	{"list with CR LF line ends", s_crlf},
	{"stored set with a damaged list", s_damaged_stored_list},
	{"two firmwares, a set each", s_two_firmwares},
	{"set folder can't be made: renamed in place", s_cpoff},
	{"NXThemes check: same firmware", s_stock_same},
	{"NXThemes check: backup, then restore", s_stock_backup_restore},
	{"NXThemes check: romfs without version file", s_stock_no_version},
	{"NXThemes check: force_delete", s_stock_force_delete},
	{"NXThemes check skipped while our list is active", s_stock_skipped},
	{"NXThemes theme on the other firmware", s_nxthemes_other_firmware},
	{"styles: dark to light and back", s_switch},
	{"styles: the light one isn't installed", s_not_installed},
	{"styles: the setting can't be read", s_setting_unknown},
	{"styles: another firmware, then back in the other style", s_firmware_both_styles},
	{"styles: back on its firmware with only the other style stored", s_restores_what_there_is},
	{"styles: two firmwares, both styles each", s_two_firmwares_both_styles},
	{"styles: the test switch keeps the setting", s_switch_and_test_switch},
	{"styles: stored set with a bad list", s_bad_light_set},
	{"styles: bad style line in the active list", s_bad_style_line},
	{"styles: other files in our places", s_switch_keeps_others},
	{"styles: no room for the old style, so it stays", s_no_room},
	{"1.0.0: its stored set comes back", s_old_set},
	{"1.0.0: its stored set, cut off", s_old_set_cut},
	{"cut off at every step: switching styles", s_cut_switch},
	{"cut off at every step: switching styles, 1.0.0's list", s_cut_switch_old_list},
	{"cut off at many steps: switching the full theme", s_cut_switch_full},
	{"cut off at every step: another firmware and back", s_cut_firmware},
	{"cut off twice: switching styles", s_cut_twice},
	{"any one step fails: switching styles", s_one_step_fails},
	{"timing: 53 files there and back, both styles", s_timing},
};

// The guard's log of a failed scenario's last run, indented
static void out_log(void)
{
	char line[LINE];
	const char* s = glog_text();
	while (*s)
	{
		const char* e = strchr(s, '\n');
		size_t n = e ? (size_t)(e - s) : strlen(s);
		if (n > sizeof(line) - 5)
			n = sizeof(line) - 5;
		memcpy(line, "    ", 4);
		memcpy(line + 4, s, n);
		line[4 + n] = 0;
		g_out(line);
		s = e ? e + 1 : s + strlen(s);
	}
}

int guard_tests_run(guard_tests_out out, guard_tests_clock clock_ms, bool exhaustive, int* passed, int* failed)
{
	char line[LINE];
	g_out = out;
	g_clock = clock_ms;
	g_exhaustive = exhaustive;
	*passed = 0;
	*failed = 0;
	if (strlen(gfs_root()) < 2)
	{
		out("Refusing to run: the file-system layer points at the SD card's own root.");
		*failed = 1;
		return 1;
	}
	fw_init(&FA, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "21.0.0");
	fw_init(&FB, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "21.1.0");
	fw_init(&FT, GUARD_TEST_HASH, "test");
	memset(&FU, 0, sizeof(FU));
	for (size_t i = 0; i < sizeof(SCENARIOS) / sizeof(SCENARIOS[0]); i++)
	{
		wipe();
		power_on();
		USE(FULL);
		g_old_dark = false;
		g_fail[0] = 0;
		glog_reset();
		SCENARIOS[i].fn();
		if (!g_fail[0])
		{
			(*passed)++;
			join(line, sizeof(line), "PASS ", SCENARIOS[i].name);
			out(line);
		}
		else
		{
			(*failed)++;
			join(line, sizeof(line), "FAIL ", SCENARIOS[i].name);
			cat(line, sizeof(line), ": ");
			cat(line, sizeof(line), g_fail);
			out(line);
			out_log();
		}
	}
	wipe();
	return *failed;
}
