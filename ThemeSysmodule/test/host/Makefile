# Added for Clearpane (2026-11-11): builds the boot guard's file logic for Linux with sanitizers and runs its
# scenario tests (the same ones the on-console test app runs). Usage: make -C ThemeSysmodule/test/host
# GUARD_TESTS (2026-12-23): guard.c's changes to the card go through test/common/guard_cut.h, for the power cuts.
CC ?= gcc
CFLAGS := -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
	-fno-omit-frame-pointer -fno-sanitize-recover=all -DGUARD_TESTS=1 -I../../source -I../common
SRC := ../../source/guard.c ../common/guard_tests.c guard_fs_posix.c host_main.c
HDR := ../../source/guard.h ../../source/guard_fs.h ../common/guard_tests.h ../common/guard_cut.h

all: run

guard_tests: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -o $@ $(SRC)

run: guard_tests
	./guard_tests

clean:
	rm -f guard_tests

.PHONY: all run clean
