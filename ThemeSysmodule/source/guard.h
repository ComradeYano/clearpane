// Added for Clearpane (2026-11-11): the boot guard's file logic. Design: design/proposals/BootGuard.md in the
// Clearpane theme project. 2026-12-23: two styles that follow System Settings > Themes (LightStyle.md there, section 1).
//
// Clearpane writes a list of the files that can crash an app on another firmware (its layout archives and the
// HOME Menu's version_hash.bin), stamped with the firmware's version hash and its style, to /config/clearpane/guard.txt:
//     clearpane-guard 2
//     hash <version hash>
//     firmware <21.0.0>
//     style <dark or light>
//     /atmosphere/contents/<title>/romfs/lyt/<file>     (one per line)
//     end
// Clearpane 1.0.0's lists say "clearpane-guard 1", have no style line and are dark.
//
// Where a list is says where its files belong. At every boot, before the HOME Menu starts, guard_run() makes the files
// follow the lists:
// - An active list made for another firmware moves its files (and then itself) to its stored set,
//   /config/clearpane/sets/<hash>-<style>/.
// - An active list for the running firmware in the style the system setting doesn't ask for changes places with the
//   set stored for the other style: its files and then its list go out, the stored list and then its files come in.
//   Without a stored set for that style nothing moves. If a file can't be moved out, everything goes back.
// - With no active list, a set stored for the running firmware moves back (list first), in the setting's style if there
//   is one.
// NXThemes Installer's own HOME Menu check (the stock module's logic) runs before that last step whenever no Clearpane
// list is active. Everything is a rename, so a boot that's cut off is finished by the next one. Plain C with no heap and
// no libnx: the file operations are in guard_fs.h.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GUARD_DIR "/config/clearpane"
#define GUARD_LIST GUARD_DIR "/guard.txt"
#define GUARD_SETS GUARD_DIR "/sets"
#define GUARD_SWITCH GUARD_DIR "/guard-test-mismatch"
#define GUARD_LOG GUARD_DIR "/guard.log"
#define GUARD_TEST_HASH "clearpanetest" // the firmware the test switch pretends to run
#define GUARD_DAMAGED "damaged"         // where a damaged list's files go
#define GUARD_MAX_PATHS 1024
#define GUARD_HASH_MAX 64

// The theme's styles, and what System Settings > Themes asks for. Unknown is 0, so a setting nobody filled in never
// moves anything.
enum
{
	GUARD_STYLE_UNKNOWN,
	GUARD_STYLE_DARK,  // Basic Dark
	GUARD_STYLE_LIGHT, // Basic Light
};

typedef struct
{
	bool known;                    // false if the firmware couldn't be read: every list then counts as another's
	char hash[GUARD_HASH_MAX + 1]; // version hash as text
	uint8_t raw[0x40];             // as set:sys returns it, last byte 0 (NXThemes' check compares these bytes)
	char display[0x20];            // "21.0.0", for the log
	int style;                     // GUARD_STYLE_*: the system setting
} GuardFirmware;

// GuardResult.list
enum
{
	GUARD_LIST_NONE,       // no active list
	GUARD_LIST_MATCH,      // made for the running firmware
	GUARD_LIST_OTHER,      // made for another firmware: its files were moved aside
	GUARD_LIST_DAMAGED,    // unreadable as a list: the paths it could parse went to sets/damaged
	GUARD_LIST_UNREADABLE, // couldn't be read at all
};

// GuardResult.swap: the active list is for the running firmware, but in the other style
enum
{
	GUARD_SWAP_NONE,    // not needed: the styles agree, or the setting couldn't be read
	GUARD_SWAP_DONE,    // the setting's style is in place now
	GUARD_SWAP_MISSING, // the setting's style isn't installed: the active one stayed
	GUARD_SWAP_FAILED,  // it couldn't be done
};

// GuardResult.stock: what NXThemes Installer's HOME Menu check did
enum
{
	STOCK_SKIPPED,       // not run: a Clearpane list was active
	STOCK_SAME,          // version_hash.bin matches the running firmware
	STOCK_NO_THEME,      // no version_hash.bin and no romfs folder
	STOCK_RESTORED,      // no theme, and a bak_<hash> backup for this firmware was put back
	STOCK_BACKED_UP,     // made for another firmware: romfs moved to bak_<hash>
	STOCK_DELETED,       // anything it couldn't sort out: the HOME Menu folder was deleted (stock behaviour)
	STOCK_FORCE_DELETED, // /config/themes/force_delete
};

typedef struct
{
	bool test_switch;                   // the test switch was on
	int list;                           // GUARD_LIST_*
	char list_hash[GUARD_HASH_MAX + 1]; // from the active list
	char list_firmware[0x20];
	int list_style;     // GUARD_STYLE_*, from the active list
	char running[0x20]; // the running firmware's display version
	int setting;        // GUARD_STYLE_*: what the system setting asks for
	int swap;           // GUARD_SWAP_*
	int now;            // GUARD_STYLE_*: the style in place when the work ended (unknown: none)
	int listed;         // valid paths in the active list
	int moved_aside;    // into a stored set
	int cpoff;          // couldn't go into the set: renamed in place to <name>.cpoff
	int replaced;       // older stored copies replaced while moving aside
	int list_stuck;     // the list couldn't follow its files (the next boot tries again)
	int stored;         // a set stored for the running firmware was found
	int restored;       // moved back from that set
	int kept;           // restore: another file was already at that path, left in place
	int failed;         // couldn't be moved at all
	int stock;          // STOCK_*
} GuardResult;

void guard_run(const GuardFirmware* fw, GuardResult* out);
// One line for the log and Clearpane's status page
const char* guard_summary(const GuardResult* r);
// Whether a version hash is usable as a folder name (1-64 letters and digits)
bool guard_hash_ok(const char* hash);

// The log: a fixed buffer guard_run writes to; the caller adds its own lines and saves it
void glog_reset(void);
void glog(const char* s);
void glog_u(uint64_t v);
void glog_x(uint64_t v);
const char* glog_text(void);
size_t glog_len(void);
