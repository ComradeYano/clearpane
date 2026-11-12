// Added for Clearpane (2026-11-11): the boot guard's scenario tests. The same file runs in the CI's Linux build
// (test/host/) and on the console in the test app (Makefile.test), each in its own scratch folder; the console run
// checks the real SD card's behaviour (renames, folder listings, timestamps) and times a full move.
#include "guard_tests.h"
#include "guard.h"
#include "guard_fs.h"

#include <stdio.h>
#include <string.h>

#define CONTENTS "/atmosphere/contents"
#define QL CONTENTS "/0100000000001000"
#define NPATHS 53
#define LINE 512

static guard_tests_out g_out;
static guard_tests_clock g_clock;
static char g_fail[LINE];
static char P[NPATHS][96];      // P[0]: the HOME Menu's version_hash.bin, then 52 layout archives over 15 titles
static GuardFirmware FA, FB, FU; // firmware A and B, and one that couldn't be read
static GuardResult R;
static char g_text[16384];

static const struct
{
	const char* tid;
	int n;
} TITLES[] = {
	{"0100000000001000", 14}, {"0100000000001001", 2}, {"0100000000001002", 4}, {"0100000000001003", 2},
	{"0100000000001004", 2},  {"0100000000001005", 2}, {"0100000000001006", 2}, {"0100000000001007", 2},
	{"0100000000001008", 6},  {"010000000000100C", 6}, {"010000000000100D", 2}, {"0100000000001012", 1},
	{"0100000000001013", 3},  {"0100000000001015", 2}, {"0100000000001048", 2},
};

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

// A path's stored copy: /config/clearpane/sets/<hash><path>
static void in_set(char* d, size_t cap, const char* hash, const char* path)
{
	join(d, cap, GUARD_SETS "/", hash);
	cat(d, cap, path);
}

static void set_dir(char* d, size_t cap, const GuardFirmware* f)
{
	join(d, cap, GUARD_SETS "/", f->hash);
}

static void theme_text(char* d, size_t cap, const char* tag, const char* path)
{
	join(d, cap, tag, ":");
	cat(d, cap, path);
}

static bool fail_at(int line, const char* what, const char* path)
{
	if (!g_fail[0])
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

static void mkparents(const char* path)
{
	char buf[GFS_PATH_MAX];
	join(buf, sizeof(buf), path, "");
	for (char* q = buf + 1; *q; q++)
		if (*q == '/')
		{
			*q = 0;
			gfs_mkdir(buf);
			*q = '/';
		}
}

static void put(const char* path, const void* data, size_t len)
{
	mkparents(path);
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
	static char buf[4096];
	size_t len = 0;
	if (gfs_read(path, buf, sizeof(buf), &len) != 0)
		return false;
	return len == n && memcmp(buf, want, n) == 0;
}

static bool holds_text(const char* path, const char* want)
{
	return holds(path, want, strlen(want));
}

/* ---------------------------------------------------------------- fixtures */

static void make_paths(void)
{
	int k = 0;
	join(P[k++], sizeof(P[0]), QL, "/version_hash.bin");
	for (size_t t = 0; t < sizeof(TITLES) / sizeof(TITLES[0]); t++)
		for (int j = 1; j <= TITLES[t].n && k < NPATHS; j++)
		{
			char name[32];
			snprintf(name, sizeof(name), "/romfs/lyt/Part%02d.szs", j);
			join(P[k], sizeof(P[0]), CONTENTS "/", TITLES[t].tid);
			cat(P[k], sizeof(P[0]), name);
			k++;
		}
}

static void fw_init(GuardFirmware* f, char c, const char* display)
{
	memset(f, 0, sizeof(*f));
	f->known = true;
	memset(f->hash, c, 40);
	f->hash[40] = 0;
	memcpy(f->raw, f->hash, 40);
	join(f->display, sizeof(f->display), display, "");
}

// The list Clearpane writes, optionally cut off before "end" or with Windows line ends, with extra lines before "end"
static void write_list(const char* where, const GuardFirmware* f, const char* extra, bool with_end, bool crlf)
{
	const char* nl = crlf ? "\r\n" : "\n";
	join(g_text, sizeof(g_text), "clearpane-guard 1", nl);
	cat(g_text, sizeof(g_text), "hash ");
	cat(g_text, sizeof(g_text), f->hash);
	cat(g_text, sizeof(g_text), nl);
	cat(g_text, sizeof(g_text), "firmware ");
	cat(g_text, sizeof(g_text), f->display);
	cat(g_text, sizeof(g_text), nl);
	for (int i = 0; i < NPATHS; i++)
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
	put_text(where, g_text);
}

// The theme's files and an active list, as Clearpane leaves them
static void install(const GuardFirmware* f, const char* tag)
{
	char t[160];
	put(P[0], f->raw, sizeof(f->raw));
	for (int i = 1; i < NPATHS; i++)
	{
		theme_text(t, sizeof(t), tag, P[i]);
		put_text(P[i], t);
	}
	put_text(QL "/fsmitm.flag", "");
	write_list(GUARD_LIST, f, "", true, false);
}

// Every file of the theme made for f with tag, under prefix ("" for their places in contents/), from index `from`
static bool theme_at(const char* prefix, const GuardFirmware* f, const char* tag, int from, int line)
{
	char p[GFS_PATH_MAX], t[160];
	for (int i = from; i < NPATHS; i++)
	{
		bool ok;
		join(p, sizeof(p), prefix, P[i]);
		if (i == 0)
			ok = holds(p, f->raw, sizeof(f->raw));
		else
		{
			theme_text(t, sizeof(t), tag, P[i]);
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
	for (int i = 0; i < NPATHS; i++)
	{
		join(p, sizeof(p), prefix, P[i]);
		if (!missing(p))
			return fail_at(line, "should be gone:", p);
	}
	return true;
}

// As if a boot had been cut off: files [from, to) already in f's stored set
static void move_to_set(const GuardFirmware* f, int from, int to)
{
	char p[GFS_PATH_MAX];
	for (int i = from; i < to; i++)
	{
		in_set(p, sizeof(p), f->hash, P[i]);
		mkparents(p);
		gfs_rename_file(P[i], p);
	}
}

static void run(const GuardFirmware* f)
{
	glog_reset();
	guard_run(f, &R);
}

/* ---------------------------------------------------------------- scenarios */

static void s_nothing(void)
{
	run(&FA);
	CHECK(R.list == GUARD_LIST_NONE, "the list should be none");
	CHECK(R.stock == STOCK_NO_THEME, "the HOME Menu check should find no theme");
	CHECK(missing(GUARD_DIR), "nothing should be created");
	CHECK(strcmp(guard_summary(&R), "no Clearpane list") == 0, "summary");
}

static void s_same_firmware(void)
{
	install(&FA, "A");
	put_text(CONTENTS "/0100000000001008/romfs/lyt/Other.szs", "other");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.listed == NPATHS, "the list should match");
	CHECK(R.stock == STOCK_SKIPPED, "the HOME Menu check should be skipped");
	CHECK(R.moved_aside == 0 && R.restored == 0 && R.failed == 0, "nothing should move");
	REQUIRE(theme_at("", &FA, "A", 0, __LINE__));
	CHECK(has(GUARD_LIST), "the list should stay");
	CHECK(missing(GUARD_SETS), "no stored sets");
	CHECK(strcmp(guard_summary(&R), "nothing to do") == 0, "summary");
}

static void s_other_firmware(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	install(&FA, "A");
	put_text(CONTENTS "/0100000000001008/romfs/lyt/Other.szs", "other");
	run(&FB);
	set_dir(set, sizeof(set), &FA);
	CHECK(R.list == GUARD_LIST_OTHER, "the list should be another firmware's");
	CHECK(R.moved_aside == NPATHS && R.failed == 0 && R.cpoff == 0 && !R.list_stuck, "every file should move aside");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(theme_at(set, &FA, "A", 0, __LINE__));
	in_set(p, sizeof(p), FA.hash, "/guard.txt");
	CHECK(missing(GUARD_LIST) && has(p), "the list should follow its files");
	CHECK(holds_text(CONTENTS "/0100000000001008/romfs/lyt/Other.szs", "other"), "another file in a themed folder stays");
	CHECK(has(QL "/fsmitm.flag"), "unlisted files stay");
	CHECK(missing(CONTENTS "/0100000000001001"), "a title folder left empty goes");
	CHECK(missing(QL "/romfs") && is_dir(QL), "the HOME Menu's empty romfs goes, its folder stays");
	CHECK(is_dir(CONTENTS "/0100000000001008/romfs/lyt"), "a folder with another file in it stays");
	CHECK(R.stock == STOCK_NO_THEME, "the HOME Menu check should then find no theme");
	CHECK(strcmp(guard_summary(&R), "switched off: made for 21.0.0, this console runs 21.1.0") == 0, "summary");
	run(&FB);
	CHECK(R.list == GUARD_LIST_NONE && R.moved_aside == 0 && R.restored == 0, "the next boot changes nothing");
	REQUIRE(theme_at(set, &FA, "A", 0, __LINE__));
}

static void s_back(void)
{
	install(&FA, "A");
	run(&FB);
	run(&FA);
	CHECK(R.stored == 1 && R.restored == NPATHS && R.kept == 0 && R.failed == 0, "every file should come back");
	REQUIRE(theme_at("", &FA, "A", 0, __LINE__));
	CHECK(has(GUARD_LIST), "the list should be active again");
	CHECK(missing(GUARD_SETS), "the emptied set should go");
	CHECK(strcmp(guard_summary(&R), "switched back on for this firmware") == 0, "summary");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.moved_aside == 0 && R.restored == 0, "then nothing to do");
}

static void s_cut_aside_then_other(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	install(&FA, "A");
	move_to_set(&FA, 1, 21);
	run(&FB);
	set_dir(set, sizeof(set), &FA);
	CHECK(R.moved_aside == NPATHS - 20 && R.failed == 0, "the rest should move");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(theme_at(set, &FA, "A", 0, __LINE__));
	in_set(p, sizeof(p), FA.hash, "/guard.txt");
	CHECK(missing(GUARD_LIST) && has(p), "the list should follow");
}

static void s_cut_aside_then_same(void)
{
	install(&FA, "A");
	move_to_set(&FA, 1, 21);
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.restored == 20 && R.moved_aside == 0, "the moved files should come back");
	REQUIRE(theme_at("", &FA, "A", 0, __LINE__));
	CHECK(missing(GUARD_SETS), "the emptied set should go");
}

static void s_cut_restore_then_other(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	install(&FA, "A");
	move_to_set(&FA, 0, 33); // the list is back, 20 files are, 33 are still stored
	run(&FB);
	set_dir(set, sizeof(set), &FA);
	CHECK(R.list == GUARD_LIST_OTHER && R.moved_aside == NPATHS - 33, "the files already back should go again");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(theme_at(set, &FA, "A", 0, __LINE__));
	in_set(p, sizeof(p), FA.hash, "/guard.txt");
	CHECK(missing(GUARD_LIST) && has(p), "the list should follow");
}

static void s_restore_keeps_others(void)
{
	char p[GFS_PATH_MAX], t[160];
	install(&FA, "A");
	run(&FB);
	put_text(P[33], "someone else's");
	run(&FA);
	CHECK(R.restored == NPATHS - 1 && R.kept == 1, "one file should be kept in its place");
	CHECK(holds_text(P[33], "someone else's"), "the other file should stay");
	in_set(p, sizeof(p), FA.hash, P[33]);
	theme_text(t, sizeof(t), "A", P[33]);
	CHECK(holds_text(p, t), "ours should stay stored");
	CHECK(has(GUARD_LIST), "the list should be active");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.kept == 1 && R.restored == 0, "the next boot should keep it too");
}

static void s_replaces_stored_copy(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	install(&FA, "A");
	in_set(p, sizeof(p), FA.hash, P[40]);
	put_text(p, "stale");
	run(&FB);
	set_dir(set, sizeof(set), &FA);
	CHECK(R.moved_aside == NPATHS && R.replaced == 1, "the stale copy should be replaced");
	REQUIRE(theme_at(set, &FA, "A", 0, __LINE__));
}

static void s_damaged_list(void)
{
	install(&FA, "A");
	write_list(GUARD_LIST, &FA, "", false, false); // no "end": cut off
	run(&FA);
	CHECK(R.list == GUARD_LIST_DAMAGED, "the list should count as damaged");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(theme_at(GUARD_SETS "/" GUARD_DAMAGED, &FA, "A", 0, __LINE__));
	CHECK(has(GUARD_SETS "/" GUARD_DAMAGED "/guard.txt") && missing(GUARD_LIST), "the list should follow");
	CHECK(R.restored == 0, "nothing should come back");
}

static void s_unsafe_paths(void)
{
	install(&FA, "A");
	put_text("/Nintendo/save.bin", "keep");
	put_text(CONTENTS "/00FF007468656D65/exefs.nsp", "module");
	put_text(QL "/x.bin", "x");
	write_list(GUARD_LIST, &FA,
			   "/Nintendo/save.bin\n" CONTENTS "/00ff007468656d65/exefs.nsp\n" QL "/romfs/../x.bin\n" QL "//x.bin\n" QL
			   "/./x.bin\n" CONTENTS "/01000000000010/x.bin\n",
			   true, false);
	run(&FA);
	CHECK(R.list == GUARD_LIST_DAMAGED && R.listed == NPATHS, "unsafe lines should make the list damaged");
	CHECK(holds_text("/Nintendo/save.bin", "keep"), "a file outside contents/ should stay");
	CHECK(holds_text(CONTENTS "/00FF007468656D65/exefs.nsp", "module"), "the module's own folder should stay");
	CHECK(holds_text(QL "/x.bin", "x"), "a path with .. should stay");
	REQUIRE(theme_at(GUARD_SETS "/" GUARD_DAMAGED, &FA, "A", 0, __LINE__));
}

static void s_test_switch(void)
{
	char set[GFS_PATH_MAX];
	install(&FA, "A");
	put_text(GUARD_SWITCH, "");
	run(&FA);
	set_dir(set, sizeof(set), &FA);
	CHECK(R.test_switch && R.list == GUARD_LIST_OTHER && R.moved_aside == NPATHS,
		  "the switch should act as another firmware");
	REQUIRE(none_at("", __LINE__));
	REQUIRE(theme_at(set, &FA, "A", 0, __LINE__));
	CHECK(strcmp(guard_summary(&R), "switched off by the test switch") == 0, "summary");
	gfs_delete_file(GUARD_SWITCH);
	run(&FA);
	CHECK(!R.test_switch && R.restored == NPATHS, "switching it off should bring the theme back");
	REQUIRE(theme_at("", &FA, "A", 0, __LINE__));
}

static void s_unknown_firmware(void)
{
	install(&FA, "A");
	run(&FU);
	CHECK(R.list == GUARD_LIST_OTHER && R.moved_aside == NPATHS, "an unknown firmware should move the set aside");
	run(&FU);
	CHECK(R.restored == 0 && R.stored == 0, "and not bring it back");
}

static void s_crlf(void)
{
	install(&FA, "A");
	write_list(GUARD_LIST, &FA, "", true, true);
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.listed == NPATHS, "a list with CR LF line ends should still match");
}

static void s_damaged_stored_list(void)
{
	char p[GFS_PATH_MAX];
	install(&FA, "A");
	run(&FB);
	in_set(p, sizeof(p), FA.hash, "/guard.txt");
	write_list(p, &FA, "", false, false);
	run(&FA);
	CHECK(R.stored == 1 && R.restored == 0, "a stored set with a damaged list should stay stored");
	REQUIRE(none_at("", __LINE__));
	CHECK(missing(GUARD_LIST), "no active list");
	CHECK(strncmp(guard_summary(&R), "problem", 7) == 0, "summary");
}

static void s_two_firmwares(void)
{
	char a[GFS_PATH_MAX], b[GFS_PATH_MAX];
	set_dir(a, sizeof(a), &FA);
	set_dir(b, sizeof(b), &FB);
	install(&FA, "A");
	run(&FB);
	install(&FB, "B");
	run(&FA);
	CHECK(R.list == GUARD_LIST_OTHER && R.moved_aside == NPATHS && R.restored == NPATHS,
		  "B's set should go aside and A's come back");
	REQUIRE(theme_at("", &FA, "A", 0, __LINE__));
	REQUIRE(theme_at(b, &FB, "B", 0, __LINE__));
	run(&FB);
	CHECK(R.moved_aside == NPATHS && R.restored == NPATHS, "and the other way round");
	REQUIRE(theme_at("", &FB, "B", 0, __LINE__));
	REQUIRE(theme_at(a, &FA, "A", 0, __LINE__));
}

static void s_cpoff(void)
{
	char set[GFS_PATH_MAX], p[GFS_PATH_MAX];
	install(&FA, "A");
	set_dir(set, sizeof(set), &FA);
	put_text(set, "a file where the set's folder would go");
	run(&FB);
	CHECK(R.cpoff == NPATHS && R.failed == 0 && R.list_stuck, "every file should be renamed in place, the list stays");
	for (int i = 0; i < NPATHS; i++)
	{
		join(p, sizeof(p), P[i], ".cpoff");
		if (!missing(P[i]) || !has(p))
		{
			fail_at(__LINE__, "should be renamed in place:", P[i]);
			return;
		}
	}
	CHECK(R.stock == STOCK_SKIPPED && is_dir(QL), "the HOME Menu check should leave our folder alone");
	CHECK(strncmp(guard_summary(&R), "problem", 7) == 0, "summary");
	run(&FB);
	CHECK(R.cpoff == 0 && R.moved_aside == 0 && R.failed == 0, "the next boot should have nothing more to move");
}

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
	install(&FA, "A");
	gfs_delete_file(P[0]); // without version_hash.bin the stock rule would delete the folder
	put_text("/config/themes/force_delete", "");
	run(&FA);
	CHECK(R.list == GUARD_LIST_MATCH && R.stock == STOCK_SKIPPED, "the HOME Menu check should be skipped");
	REQUIRE(theme_at("", &FA, "A", 1, __LINE__));
	CHECK(has("/config/themes/force_delete"), "force_delete should wait for a boot without a Clearpane list");
}

static void s_nxthemes_other_firmware(void)
{
	char a[GFS_PATH_MAX], bak[GFS_PATH_MAX];
	set_dir(a, sizeof(a), &FA);
	join(bak, sizeof(bak), QL "/bak_", FB.hash);
	install(&FA, "A");
	run(&FB);
	// On firmware B (the other MMC) NXThemes Installer installs a HOME Menu theme
	put(QL "/version_hash.bin", FB.raw, sizeof(FB.raw));
	put_text(P[3], "nxthemes B");
	run(&FA);
	CHECK(R.stock == STOCK_BACKED_UP && R.restored == NPATHS && R.kept == 0,
		  "on A: that theme backed up the stock way, ours back");
	REQUIRE(theme_at("", &FA, "A", 0, __LINE__));
	run(&FB);
	CHECK(R.moved_aside == NPATHS && R.stock == STOCK_RESTORED, "on B: ours aside, that theme restored the stock way");
	CHECK(holds_text(P[3], "nxthemes B") && holds(QL "/version_hash.bin", FB.raw, sizeof(FB.raw)),
		  "B's theme should be back");
	REQUIRE(theme_at(a, &FA, "A", 0, __LINE__));
	CHECK(missing(bak), "B's backup folder should be gone");
}

static void s_timing(void)
{
	char line[LINE];
	install(&FA, "A");
	const uint64_t t0 = g_clock();
	run(&FB);
	const uint64_t t1 = g_clock();
	run(&FA);
	const uint64_t t2 = g_clock();
	CHECK(R.restored == NPATHS, "the round trip should bring every file back");
	snprintf(line, sizeof(line), "  timing: %d files moved aside in %u ms, back in %u ms", NPATHS, (unsigned)(t1 - t0),
			 (unsigned)(t2 - t1));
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
	{"timing: 53 files there and back", s_timing},
};

static void wipe(void)
{
	gfs_rmtree("/");
	gfs_mkdir("/");
}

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

int guard_tests_run(guard_tests_out out, guard_tests_clock clock_ms, int* passed, int* failed)
{
	char line[LINE];
	g_out = out;
	g_clock = clock_ms;
	*passed = 0;
	*failed = 0;
	if (strlen(gfs_root()) < 2)
	{
		out("Refusing to run: the file-system layer points at the SD card's own root.");
		*failed = 1;
		return 1;
	}
	make_paths();
	fw_init(&FA, 'a', "21.0.0");
	fw_init(&FB, 'b', "21.1.0");
	memset(&FU, 0, sizeof(FU));
	for (size_t i = 0; i < sizeof(SCENARIOS) / sizeof(SCENARIOS[0]); i++)
	{
		wipe();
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
