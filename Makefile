# felpa - Makefile (Linux, macOS, BSD, Android/Termux, iOS-SDK via clang)
CC      ?= cc
PREFIX  ?= /usr/local
DESTDIR ?=
AR      ?= ar
CFLAGS  ?= -O2
WARN    := -Wall -Wextra -Wpedantic -std=c11
INC     := -Iinclude -Isrc
UNAME_S := $(shell uname -s 2>/dev/null)

ifeq ($(OS),Windows_NT)
  PLAT_SRC := src/platform/win32.c
  EXE := .exe
  LIBS :=
else
  PLAT_SRC := src/platform/posix.c
  EXE :=
  LIBS := -lm -lpthread
endif

CORE_SRC := $(wildcard src/core/*.c)
CORE_OBJ := $(patsubst src/%.c,build/%.o,$(CORE_SRC)) build/platform/plat.o

ifeq ($(OS),Windows_NT)
  EXTRA_BINS :=
else
  EXTRA_BINS := build/files$(EXE)
endif

all: build/libfelpa.a build/demo$(EXE) build/opencode$(EXE) build/felpa$(EXE) $(EXTRA_BINS)

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) $(INC) -c $< -o $@

build/platform/plat.o: $(PLAT_SRC)
	@mkdir -p build/platform
	$(CC) $(CFLAGS) $(WARN) $(INC) -c $< -o $@

build/libfelpa.a: $(CORE_OBJ)
	$(AR) rcs $@ $^

build/demo$(EXE): examples/demo.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/test_felpa$(EXE): tests/test_felpa.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/test_ext$(EXE): tests/test_ext.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/test_snapshot$(EXE): tests/test_snapshot.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/files$(EXE): examples/files.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/opencode$(EXE): examples/opencode.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/felpa$(EXE): examples/felpa.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

build/test_ios$(EXE): tests/test_ios.c $(CORE_SRC) src/platform/ios.c
	$(CC) $(CFLAGS) $(WARN) $(INC) tests/test_ios.c $(CORE_SRC) src/platform/ios.c -o $@ $(LIBS)

build/bench$(EXE): bench/bench.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) $< -Lbuild -lfelpa $(LIBS) -o $@

# Fuzz driver: replays corpus files and runs random mutations (libFuzzer: build with clang -DFELPA_LIBFUZZER).
build/fuzz_input$(EXE): tests/fuzz_input.c $(CORE_SRC)
	$(CC) -g -O1 -fsanitize=address,undefined $(WARN) $(INC) $< src/core/input.c src/core/util.c src/core/width_table.c -o $@ $(LIBS)

test: build/test_felpa$(EXE) build/test_ext$(EXE) build/test_snapshot$(EXE) build/test_ios$(EXE)
	./build/test_felpa$(EXE)
	./build/test_ext$(EXE)
	./build/test_snapshot$(EXE)
	./build/test_ios$(EXE)

bench: build/bench$(EXE)
	./build/bench$(EXE) 300

fuzz: build/fuzz_input$(EXE)
	./build/fuzz_input$(EXE)

# Installation: library, headers, and a pkg-config file (make install PREFIX=... DESTDIR=...).
build/felpa.pc: packaging/felpa.pc.in
	@mkdir -p build
	sed -e 's|@PREFIX@|$(PREFIX)|' -e 's|@LIBS@|$(LIBS)|' packaging/felpa.pc.in > $@

install: all build/felpa.pc
	install -d $(DESTDIR)$(PREFIX)/lib/pkgconfig $(DESTDIR)$(PREFIX)/include/felpa $(DESTDIR)$(PREFIX)/bin
	install -m 644 build/libfelpa.a $(DESTDIR)$(PREFIX)/lib/
	install -m 644 include/felpa/felpa.h include/felpa/felpa_ios.h $(DESTDIR)$(PREFIX)/include/felpa/
	install -m 644 build/felpa.pc $(DESTDIR)$(PREFIX)/lib/pkgconfig/

# iOS static library (needs Xcode; not runnable on Linux). Host app supplies the surface, see felpa_ios.h.
ios:
	xcrun -sdk iphoneos clang -arch arm64 -std=c11 -Wall -Wextra -Wpedantic -Iinclude -Isrc -c \
	  $(CORE_SRC) src/platform/ios.c
	@echo "compiled iOS objects; archive them with: xcrun libtool -static -o libfelpa-ios.a <objects>"

# Statically linked demo (Linux/glibc or musl toolchains): a single file that runs anywhere on this OS.
static: examples/demo.c examples/files.c build/libfelpa.a
	$(CC) $(CFLAGS) $(WARN) $(INC) -static $< -Lbuild -lfelpa $(LIBS) -o build/demo-static
	$(CC) $(CFLAGS) $(WARN) $(INC) -static examples/opencode.c -Lbuild -lfelpa $(LIBS) -o build/opencode-static
	$(CC) $(CFLAGS) $(WARN) $(INC) -static examples/files.c -Lbuild -lfelpa $(LIBS) -o build/files-static
	strip build/files-static
	@mkdir -p bin
	cp build/files-static bin/felpa-files
	@file bin/felpa-files && ls -la bin/felpa-files

# Sanitizers: AddressSanitizer + UBSan (POSIX toolchains with -fsanitize).
asan:
	$(CC) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(WARN) $(INC) \
	  tests/test_felpa.c $(CORE_SRC) $(PLAT_SRC) -o build/test_asan $(LIBS)
	./build/test_asan
	$(CC) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(WARN) $(INC) \
	  tests/test_ext.c $(CORE_SRC) $(PLAT_SRC) -o build/test_ext_asan $(LIBS)
	./build/test_ext_asan

clean:
	rm -rf build

.PHONY: all test asan bench fuzz static install ios clean
