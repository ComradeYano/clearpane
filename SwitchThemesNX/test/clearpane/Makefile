# Added for Clearpane (2026-11-12): builds the parts-only install's animation edits and the install record for Linux
# with sanitizers and runs their tests (tests.cpp). 2026-12-23: Install and Remove as well, with the boot guard, on a folder
# that stands in for the SD card (install_tests.cpp). Its groups are runs of their own, so they can go side by side.
# Usage: make -j4 -C SwitchThemesNX/test/clearpane
CXX ?= g++
SRC := ../../source
ENGINE := $(SRC)/SwitchThemesCommon
GUARD := ../../../ThemeSysmodule
SANITIZE := -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all

# Clearpane's own code, with the app's own warning flags (-Wall -Werror, gnu++20): the bundled nlohmann/json 3.9.1 builds
# clean with them. include/ stands in for the zlib and mbed TLS headers.
OWN := -Wall -Werror $(SANITIZE) -DCLEARPANE_TESTS -isystem include
# What it stands on (NXThemes Installer's code, miniz, the guard tests' file system), as it comes
BASE := -O1 -g -w -DVER_NUM='"test"' -I$(GUARD)/source

vpath %.cpp $(SRC)/SwitchTools $(SRC) $(ENGINE) $(ENGINE)/SarcLib $(ENGINE)/Fonts $(ENGINE)/BinaryReadWrite
vpath %.c $(GUARD)/source $(GUARD)/test/host

RECORD := $(addprefix build/own/,tests.o ClearpaneAnim.o ClearpaneRecord.o)
INSTALL := $(addprefix build/own/,install_tests.o ClearpaneInstall.o ClearpaneRecord.o ClearpaneYaz0.o guard.o) \
	$(addprefix build/base/,fs.o Version.o Common.o Yaz0.o TTF.o Buffer.o guard_fs_posix.o miniz_impl.o)
RUNS := $(addprefix run-,basics cut-new cut-upgrade cut-style cut-parts cut-firmware cut-remove)

all: run

run: run-record $(RUNS)

run-record: build/clearpane_tests
	./build/clearpane_tests

$(RUNS): run-%: build/install_tests
	./build/install_tests $*

build/clearpane_tests: $(RECORD)
	$(CXX) $(SANITIZE) -o $@ $^

build/install_tests: $(INSTALL)
	$(CXX) $(SANITIZE) -o $@ $^

build/own/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) -std=gnu++20 $(OWN) -MMD -c -o $@ $<

build/own/%.o: %.c
	@mkdir -p $(@D)
	$(CC) -std=gnu11 $(OWN) -MMD -c -o $@ $<

build/base/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) -std=gnu++20 $(BASE) -MMD -c -o $@ $<

build/base/%.o: %.c
	@mkdir -p $(@D)
	$(CC) -std=gnu11 $(BASE) -MMD -c -o $@ $<

clean:
	rm -rf build

-include $(wildcard build/*/*.d)

.PHONY: all run run-record $(RUNS) clean
