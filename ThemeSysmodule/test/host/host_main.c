// Added for Clearpane (2026-11-11): runs the boot guard's scenario tests on Linux, in a temporary folder.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "guard_tests.h"

void gfs_posix_init(const char* root);

static void out(const char* line)
{
	puts(line);
}

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

int main(void)
{
	char root[] = "/tmp/clearpane-guardtest.XXXXXX";
	if (!mkdtemp(root))
	{
		perror("mkdtemp");
		return 2;
	}
	gfs_posix_init(root);
	int passed = 0, failed = 0;
	guard_tests_run(out, now_ms, true, &passed, &failed);
	printf("\n%d passed, %d failed\n", passed, failed);
	rmdir(root); // the tests leave it empty
	return (failed || !passed) ? 1 : 0;
}
