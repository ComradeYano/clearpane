// Added for Clearpane (2026-11-11): the boot guard's scenario tests (guard_tests.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef void (*guard_tests_out)(const char* line);
typedef uint64_t (*guard_tests_clock)(void);

// Runs every scenario in the file-system layer's root folder, which it wipes first and leaves empty. Refuses to run
// on the SD card's own root. `exhaustive` cuts the power after every single step (Linux); otherwise after a sample of
// them, so the console's run stays short. Returns the number of failures.
int guard_tests_run(guard_tests_out out, guard_tests_clock clock_ms, bool exhaustive, int* passed, int* failed);
