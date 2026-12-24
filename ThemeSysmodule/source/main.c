// Modified for Clearpane (2026-11-11): the boot guard (design: design/proposals/BootGuard.md in the Clearpane theme
// project). Based on NXThemes Installer's update-detection module by exelix (GPL-2.0).
// - The file work is in guard.c: Clearpane's guard list for every app it themes, then the stock HOME Menu check
//   (moved there unchanged). It runs as soon as the module starts, before waiting for the HOME Menu.
// - The HOME Menu is still held with the stock hook until that work is done, as a safety net.
// - No fatal errors: if anything fails the work is skipped and the HOME Menu starts. The one exception is a HOME Menu
//   this module holds that can't be started, where a fatal screen naming the module is more use than a black screen.
// - The hook is released if the HOME Menu never starts (maintenance mode) or started before the hook was set.
// - A boot log with timings (/config/clearpane/guard.log): when the overlay and the HOME Menu were created.
// - NRO_BUILD (Makefile.test) builds a test app that runs the guard's scenario tests on the SD card instead.
// - 2026-12-23: reads System Settings > Themes too (Basic Dark / Basic Light), for the theme's two styles.
#include <switch.h>
#include <string.h>

#include "guard.h"
#include "guard_fs.h"
#include "guard_fs_nx.h"

#define QLAUNCH_ID 0x0100000000001000ULL
#define OVERLAY_ID 0x010000000000100CULL

// This version tag is used by the theme installer to detect the version of the sysmodule from the binary.
// Clearpane keeps NXThemes Installer 3.0.2's tag, so that app doesn't offer to replace this module, and adds its own
// so Clearpane can tell the two apart.
volatile char version_tag[] = "THEME_SYMODULE:3=";
volatile char clearpane_tag[] = "CLEARPANE_GUARD:2=";

static FsFileSystem sdCard;
static SetSysFirmwareVersion fw;
static bool fw_ok;
static int setting = GUARD_STYLE_UNKNOWN; // System Settings > Themes; unknown never changes the style

static void init_cur_version(void)
{
	if (R_SUCCEEDED(setsysInitialize()))
	{
		if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw)))
		{
			fw_ok = true;
			hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
		}
		ColorSetId color = ColorSetId_Dark;
		if (R_SUCCEEDED(setsysGetColorSetId(&color)))
			setting = color == ColorSetId_Light  ? GUARD_STYLE_LIGHT
					  : color == ColorSetId_Dark ? GUARD_STYLE_DARK
												 : GUARD_STYLE_UNKNOWN;
		setsysExit();
	}

	// Should not be needed, but just in case.
	fw.version_hash[sizeof(fw.version_hash) - 1] = 0;
}

static void tag_text(char* out, size_t cap)
{
	size_t i = 0;
	for (; i + 1 < cap && clearpane_tag[i]; i++)
		out[i] = clearpane_tag[i];
	out[i] = 0;
}

#if !defined(NRO_BUILD)
#pragma message "SYSMODULE BUILD"

static Event homeMenuLaunched;
static bool sm_ok, pm_ok, hooked, fs_ok, sd_ok;
static Result hook_rc;

// We try to have the smallest impact on memory as possible.
// By default, we don't use the heap at all.
void* __libnx_aligned_alloc(size_t alignment, size_t size)
{
	return NULL;
}

void __libnx_free(void* p)
{
}

void __libnx_initheap(void)
{
}

u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;
u32 __nx_fsdev_direntry_cache_size = 1;

void __attribute__((weak)) __appInit(void)
{
	// Without sm nothing works; nothing is held either, so the HOME Menu starts as normal
	if (R_FAILED(smInitialize()))
		return;
	sm_ok = true;

	// pmdmnt was changed with fw updates, libnx needs to know hos version to call the correct functions.
	// Without the version, pm:dmnt isn't used at all.
	init_cur_version();
	if (fw_ok && R_SUCCEEDED(pmdmntInitialize()))
	{
		pm_ok = true;
		// Try to do this as fast as possible.
		// In ams source code, the create process hook is a global variable: only one hook can be set at a time,
		// it clears itself when it fires, and this call fails while another program holds it.
		hook_rc = pmdmntHookToCreateProcess(&homeMenuLaunched, QLAUNCH_ID);
		hooked = R_SUCCEEDED(hook_rc);
	}

	if (R_SUCCEEDED(fsInitialize()))
	{
		fs_ok = true;
		// We use this directly because we don't want to depend on fsdev which requires malloc
		sd_ok = R_SUCCEEDED(fsOpenSdCardFileSystem(&sdCard));
	}
}

void __attribute__((weak)) __appExit(void)
{
	if (sd_ok)
		fsFsClose(&sdCard);
	if (fs_ok)
		fsExit();
	if (hooked)
		eventClose(&homeMenuLaunched);
	if (pm_ok)
		pmdmntExit();
	if (sm_ok)
		smExit();
}

#define PM_MODULE 15
#define PM_ALREADY_STARTED 2
#define MS(x) ((u64)(x) * 1000000ULL)

static u64 tick_ms(u64 tick)
{
	return armTicksToNs(tick) / 1000000ULL;
}

static bool running(u64 program_id)
{
	u64 pid = 0;
	return pm_ok && R_SUCCEEDED(pmdmntGetProcessId(&pid, program_id)) && pid != 0;
}

static void log_yes_no(const char* label, bool v)
{
	glog(label);
	glog(v ? "yes" : "no");
}

// Starts the HOME Menu the hook holds. "Already started" counts as done: see release_hook().
static void start_home_menu(void)
{
	Result rc = 0;
	for (int i = 0; i < 5; i++)
	{
		u64 pid = 0;
		rc = pmdmntGetProcessId(&pid, QLAUNCH_ID);
		if (R_SUCCEEDED(rc))
		{
			rc = pmdmntStartProcess(pid);
			if (R_SUCCEEDED(rc) || (R_MODULE(rc) == PM_MODULE && R_DESCRIPTION(rc) == PM_ALREADY_STARTED))
				return;
		}
		svcSleepThread(MS(20));
	}
	// The one fatal error left: a HOME Menu this module holds that can't be started would leave a black screen.
	fatalThrow(rc);
}

// Stops waiting for the HOME Menu: releases the hook, and if the HOME Menu exists by now, makes sure it runs. The
// hook may have caught it just before it was released; starting one that already runs only answers "already started".
static void release_hook(void)
{
	pmdmntClearHook(1); // 1: the program id hook (Atmosphère's HookType_ProgramId)
	if (running(QLAUNCH_ID))
		start_home_menu();
}

static void fill_firmware(GuardFirmware* g)
{
	memset(g, 0, sizeof(*g));
	g->style = setting;
	if (!fw_ok)
		return;
	size_t n = 0;
	while (n < GUARD_HASH_MAX && n < sizeof(fw.version_hash) && fw.version_hash[n])
		n++;
	memcpy(g->hash, fw.version_hash, n);
	g->hash[n] = 0;
	memcpy(g->raw, fw.version_hash, sizeof(g->raw));
	g->raw[sizeof(g->raw) - 1] = 0;
	n = 0;
	while (n + 1 < sizeof(g->display) && n < sizeof(fw.display_version) && fw.display_version[n])
	{
		g->display[n] = fw.display_version[n];
		n++;
	}
	g->display[n] = 0;
	g->known = guard_hash_ok(g->hash);
}

int main(int argc, char* argv[])
{
	const u64 freq = armGetSystemTickFreq();
	const u64 t0 = armGetSystemTick();
	char tag[32];
	tag_text(tag, sizeof(tag));
	glog_reset();
	glog("Clearpane boot guard (");
	glog(tag);
	glog("), started ");
	glog_u(tick_ms(t0));
	glog(" ms after power-on\n");
	const bool home0 = running(QLAUNCH_ID), overlay0 = running(OVERLAY_ID);

	// The work, before waiting for anything
	GuardFirmware gfw;
	GuardResult res;
	fill_firmware(&gfw);
	memset(&res, 0, sizeof(res));
	if (sd_ok)
	{
		gfs_nx_init(&sdCard, "");
		guard_run(&gfw, &res);
	}
	else
		glog("SD card not available: nothing checked\n");
	const u64 t1 = armGetSystemTick();
	const bool home1 = running(QLAUNCH_ID), overlay1 = running(OVERLAY_ID);

	// Hold the HOME Menu until now (stock), noting when the overlay appears
	u64 t_overlay = overlay1 ? t1 : 0, t_hook = 0, t_started = 0;
	const char* held = NULL;
	if (hooked)
	{
		// Some bad SD cards are stupidly slow to boot, even 2 minutes: wait up to 5 minutes, as stock.
		const u64 deadline = t1 + 300 * freq;
		u64 home_unheld = 0;
		for (;;)
		{
			const Result rc = eventWait(&homeMenuLaunched, MS(5));
			const u64 now = armGetSystemTick();
			if (!t_overlay && running(OVERLAY_ID))
				t_overlay = now;
			if (R_SUCCEEDED(rc))
			{
				t_hook = now;
				start_home_menu();
				t_started = armGetSystemTick();
				held = "held until the work was done";
				break;
			}
			// Running without the hook firing: it was created before the hook was set
			if (running(QLAUNCH_ID))
			{
				if (!home_unheld)
					home_unheld = now;
				else if (now - home_unheld > freq / 2)
				{
					release_hook();
					held = "already running when the hook was set: not held";
					break;
				}
			}
			if (now > deadline || rc != KERNELRESULT(TimedOut))
			{
				release_hook();
				held = now > deadline ? "didn't start within 5 minutes (maintenance mode?): hook released"
									  : "waiting failed: hook released";
				break;
			}
		}
	}
	else
		held = pm_ok ? "not held: the hook was taken (another module uses it)"
					 : "not held: pm:dmnt unavailable (firmware version unknown)";

	// Keep noting when the overlay appears, for up to 15 s more
	if (!t_overlay && pm_ok)
	{
		const u64 until = armGetSystemTick() + 15 * freq;
		while (armGetSystemTick() < until)
		{
			if (running(OVERLAY_ID))
			{
				t_overlay = armGetSystemTick();
				break;
			}
			svcSleepThread(MS(5));
		}
	}

	glog("work: ended ");
	glog_u(tick_ms(t1));
	glog(" ms after power-on, took ");
	glog_u(tick_ms(t1 - t0));
	glog(" ms\n");
	log_yes_no("before the work: HOME Menu ", home0);
	log_yes_no(", overlay ", overlay0);
	log_yes_no("\nwhen the work ended: HOME Menu ", home1);
	log_yes_no(", overlay ", overlay1);
	glog("\nHOME Menu: ");
	glog(held);
	if (!hooked && pm_ok)
	{
		glog(" (");
		glog_x(hook_rc);
		glog(")");
	}
	if (t_hook)
	{
		glog("; created by ");
		glog_u(tick_ms(t_hook));
		glog(" ms, started ");
		glog_u(tick_ms(t_started));
		glog(" ms");
	}
	glog("\noverlay: ");
	if (t_overlay)
	{
		glog("created by ");
		glog_u(tick_ms(t_overlay));
		glog(t_overlay <= t1 ? " ms, before the work ended\n" : " ms, after the work ended\n");
	}
	else
		glog(pm_ok ? "not seen within 15 s\n" : "unknown\n");

	if (sd_ok && gfs_type(GUARD_DIR) == GFS_DIR)
		gfs_write(GUARD_LOG, glog_text(), glog_len());

	// Cleanly exit to free sysmodule memory
	return 0;
}

#else
#pragma message "NRO BUILD"
// The test app: runs the guard's scenario tests in SD:/clearpane-guardtest/ (wiped first, left empty but for the
// report), from the homebrew menu. It doesn't hook or hold anything.
#include <stdio.h>
#include "guard_tests.h"

#define TEST_ROOT "/clearpane-guardtest"

static char g_report[32768];
static size_t g_report_n;

static void report_line(const char* line)
{
	printf("%s\n", line);
	consoleUpdate(NULL);
	for (const char* s = line; *s && g_report_n + 2 < sizeof(g_report); s++)
		g_report[g_report_n++] = *s;
	if (g_report_n + 1 < sizeof(g_report))
		g_report[g_report_n++] = '\n';
	g_report[g_report_n] = 0;
}

static uint64_t now_ms(void)
{
	return armTicksToNs(armGetSystemTick()) / 1000000ULL;
}

int main(int argc, char* argv[])
{
	consoleInit(NULL);
	padConfigureInput(1, HidNpadStyleSet_NpadStandard);
	PadState pad;
	padInitializeDefault(&pad);

	init_cur_version();
	char tag[32], line[160];
	tag_text(tag, sizeof(tag));
	snprintf(line, sizeof(line), "Clearpane guard test (%s), firmware %s", tag, fw_ok ? fw.display_version : "unknown");
	report_line(line);
	// The one thing the scenarios can't check: what this console answers for its own setting
	snprintf(line, sizeof(line), "System Settings > Themes: %s",
			 setting == GUARD_STYLE_LIGHT  ? "Basic Light"
			 : setting == GUARD_STYLE_DARK ? "Basic Dark"
										   : "couldn't be read");
	report_line(line);
	report_line("Scenarios run in SD:" TEST_ROOT "/ (wiped first). This takes a few minutes.");
	report_line("");

	if (R_FAILED(fsOpenSdCardFileSystem(&sdCard)))
		report_line("Can't open the SD card.");
	else
	{
		int passed = 0, failed = 0;
		gfs_nx_init(&sdCard, TEST_ROOT);
		guard_tests_run(report_line, now_ms, false, &passed, &failed);
		snprintf(line, sizeof(line), "Done: %d passed, %d failed.", passed, failed);
		report_line("");
		report_line(line);
		gfs_nx_init(&sdCard, "");
		gfs_mkdir(TEST_ROOT);
		if (gfs_write(TEST_ROOT "/report.txt", g_report, g_report_n) == 0)
			printf("Report: SD:" TEST_ROOT "/report.txt\n");
		else
			printf("The report couldn't be saved.\n");
		fsFsClose(&sdCard);
	}
	printf("\nPress + to exit.\n");

	while (appletMainLoop())
	{
		padUpdate(&pad);
		if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
			break;
		consoleUpdate(NULL);
	}
	consoleExit(NULL);
	return 0;
}
#endif
