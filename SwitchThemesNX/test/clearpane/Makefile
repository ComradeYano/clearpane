# Added for Clearpane (2026-11-12): builds the parts-only install's animation edits and the install record for Linux
# with sanitizers and runs their tests (tests.cpp). Usage: make -C SwitchThemesNX/test/clearpane
CXX ?= g++
# the app's own warning flags (-Wall -Werror, gnu++20): the bundled nlohmann/json 3.9.1 builds clean with them
CXXFLAGS := -std=gnu++20 -O1 -g -Wall -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
	-fno-sanitize-recover=all
SRC := ../../source/SwitchTools/ClearpaneAnim.cpp ../../source/SwitchTools/ClearpaneRecord.cpp tests.cpp
HDR := ../../source/SwitchTools/ClearpaneAnim.hpp ../../source/SwitchTools/ClearpaneRecord.hpp

all: run

clearpane_tests: $(SRC) $(HDR)
	$(CXX) $(CXXFLAGS) -o $@ $(SRC)

run: clearpane_tests
	./clearpane_tests

clean:
	rm -f clearpane_tests

.PHONY: all run clean
