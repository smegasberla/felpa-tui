#!/bin/sh
# felpa installer (POSIX: Linux, macOS, BSDs, Termux).
#
# Configures with CMake, builds the static library, optionally runs the test
# suite, installs the headers/library/package metadata, and records the
# install manifest for scripts/uninstall.sh.
#
# Usage:
#   ./scripts/install.sh
#   ./scripts/install.sh --prefix "$HOME/.local"
#   sudo ./scripts/install.sh --prefix /usr/local
#   DESTDIR=/tmp/pkg ./scripts/install.sh --prefix /usr
#
# Options:
#   -p, --prefix DIR     Install prefix (default: $PREFIX or /usr/local)
#   -b, --build-dir DIR  CMake build directory (default: build)
#   -j, --jobs N         Parallel build jobs (default: detected)
#       --debug          Configure a Debug build
#       --no-tests       Do not build or run the test suite
#       --with-examples  Build examples too
#       --no-build       Install an existing configured build
#       --make           Force the make fallback even if CMake is installed
#       --dry-run        Print commands without running them
#   -h, --help           Show this help
#
# Environment:
#   PREFIX, DESTDIR, CC, CFLAGS are honored.
#
# If CMake is not available, the script falls back to `make install` on POSIX.
# The fallback installs the library, headers, and pkg-config file, but not the
# CMake package files.

set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)

PREFIX_ARG=${PREFIX:-}
BUILD_DIR=build
JOBS=
BUILD_TYPE=Release
RUN_TESTS=1
WITH_EXAMPLES=0
NO_BUILD=0
FORCE_MAKE=0
DRY_RUN=0
DESTDIR=${DESTDIR:-}

usage() {
    awk 'NR > 1 { if ($0 !~ /^#/) exit; sub(/^# ?/, ""); print }' "$0"
    exit 0
}

die() {
    printf 'install.sh: error: %s\n' "$*" >&2
    exit 1
}

info() {
    printf '%s\n' "$*"
}

run() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '  +'
        for arg in "$@"; do printf ' %s' "$arg"; done
        printf '\n'
        return 0
    fi
    "$@"
}

run_env() {
    # run_env VAR=VALUE command...
    assign=$1
    shift
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '  + %s' "$assign"
        for arg in "$@"; do printf ' %s' "$arg"; done
        printf '\n'
        return 0
    fi
    env "$assign" "$@"
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        -p|--prefix)
            [ "$#" -ge 2 ] || die "$1 needs a value"
            PREFIX_ARG=$2
            shift 2
            ;;
        -b|--build-dir)
            [ "$#" -ge 2 ] || die "$1 needs a value"
            BUILD_DIR=$2
            shift 2
            ;;
        -j|--jobs)
            [ "$#" -ge 2 ] || die "$1 needs a value"
            JOBS=$2
            shift 2
            ;;
        --debug)
            BUILD_TYPE=Debug
            shift
            ;;
        --no-tests)
            RUN_TESTS=0
            shift
            ;;
        --with-examples)
            WITH_EXAMPLES=1
            shift
            ;;
        --no-build)
            NO_BUILD=1
            shift
            ;;
        --make)
            FORCE_MAKE=1
            shift
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            ;;
        *)
            die "unknown option: $1 (try --help)"
            ;;
    esac
done

[ -f "$ROOT/CMakeLists.txt" ] || die "CMakeLists.txt not found in $ROOT"

# Make the build directory absolute without requiring realpath.
case "$BUILD_DIR" in
    /*) ;;
    *) BUILD_DIR="$ROOT/$BUILD_DIR" ;;
esac

if [ -z "$PREFIX_ARG" ]; then
    PREFIX_ARG=/usr/local
fi
case "$PREFIX_ARG" in
    /*) PREFIX=$PREFIX_ARG ;;
    *) PREFIX=$PWD/$PREFIX_ARG ;;
esac
# Strip a single trailing slash except for "/".
if [ "$PREFIX" != "/" ]; then
    PREFIX=${PREFIX%/}
fi
[ "$PREFIX" != "/" ] || die "refusing to use / as the install prefix"
[ -n "$PREFIX" ] || die "empty install prefix"

if [ -n "$DESTDIR" ]; then
    DESTDIR=${DESTDIR%/}
fi

if [ -z "$JOBS" ]; then
    JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || getconf NPROCESSORS_ONLN 2>/dev/null || printf '2')
    case "$JOBS" in
        ''|*[!0-9]*) JOBS=2 ;;
    esac
fi

real_prefix=$PREFIX
if [ -n "$DESTDIR" ]; then
    real_prefix=$DESTDIR$PREFIX
fi

info "felpa installer"
info "  source:     $ROOT"
info "  prefix:     $PREFIX"
if [ -n "$DESTDIR" ]; then
    info "  DESTDIR:    $DESTDIR"
    info "  staged at:  $real_prefix"
fi
info "  build dir:  $BUILD_DIR"
info "  build type: $BUILD_TYPE"
info "  jobs:       $JOBS"
info "  tests:      $([ "$RUN_TESTS" -eq 1 ] && echo yes || echo no)"
info "  examples:   $([ "$WITH_EXAMPLES" -eq 1 ] && echo yes || echo no)"
info ""

write_info() {
    if [ "$DRY_RUN" -eq 1 ]; then
        return 0
    fi
    mkdir -p "$BUILD_DIR"
    {
        printf 'prefix=%s\n' "$PREFIX"
        printf 'destdir=%s\n' "$DESTDIR"
        printf 'build_type=%s\n' "$BUILD_TYPE"
        printf 'version=1.1.0\n'
    } > "$BUILD_DIR/felpa-install-info.txt"
}

verify_install() {
    if [ "$DRY_RUN" -eq 1 ]; then
        return 0
    fi
    found_lib=0
    for libdir in lib lib64; do
        if [ -f "$real_prefix/$libdir/libfelpa.a" ] || [ -f "$real_prefix/$libdir/felpa.lib" ]; then
            found_lib=1
        fi
    done
    [ "$found_lib" -eq 1 ] || info "warning: libfelpa.a was not found under $real_prefix"
    if [ ! -f "$real_prefix/include/felpa/felpa.h" ]; then
        die "felpa.h was not found under $real_prefix/include/felpa"
    fi
    if [ ! -f "$real_prefix/include/felpa/felpa_ios.h" ]; then
        info "warning: felpa_ios.h was not found under $real_prefix/include/felpa"
    fi
}

have_cmake=0
if command -v cmake >/dev/null 2>&1; then
    have_cmake=1
fi
if [ "$FORCE_MAKE" -eq 1 ]; then
    have_cmake=0
fi

if [ "$have_cmake" -eq 1 ]; then
    if [ "$NO_BUILD" -eq 0 ]; then
        examples=OFF
        [ "$WITH_EXAMPLES" -eq 1 ] && examples=ON
        tests=OFF
        [ "$RUN_TESTS" -eq 1 ] && tests=ON

        info "==> configuring"
        run cmake -S "$ROOT" -B "$BUILD_DIR" \
            -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
            -DCMAKE_INSTALL_PREFIX="$PREFIX" \
            -DFELPA_BUILD_EXAMPLES="$examples" \
            -DFELPA_BUILD_TESTS="$tests"

        info "==> building"
        run cmake --build "$BUILD_DIR" --parallel "$JOBS"

        if [ "$RUN_TESTS" -eq 1 ]; then
            info "==> testing"
            run ctest --test-dir "$BUILD_DIR" --output-on-failure
        else
            info "==> skipping tests (--no-tests)"
        fi
    else
        [ -f "$BUILD_DIR/CMakeCache.txt" ] || die "--no-build requested but $BUILD_DIR/CMakeCache.txt does not exist"
        info "==> using existing build (--no-build)"
    fi

    info "==> installing"
    if [ -n "$DESTDIR" ]; then
        run_env "DESTDIR=$DESTDIR" cmake --install "$BUILD_DIR" --prefix "$PREFIX"
    else
        run cmake --install "$BUILD_DIR" --prefix "$PREFIX"
    fi

    write_info
    verify_install

    info ""
    info "Installed felpa 1.1.0 to $real_prefix"
    info ""
    info "Compile with CMake:"
    info "  find_package(felpa 1.1 CONFIG REQUIRED)"
    info "  target_link_libraries(app PRIVATE felpa::felpa)"
    info "  cmake -DCMAKE_PREFIX_PATH=$PREFIX ..."
    info ""
    info "Compile with pkg-config:"
    info "  export PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig:\$PKG_CONFIG_PATH"
    info "  cc app.c \$(pkg-config --cflags --libs felpa) -o app"
    info ""
    info "Uninstall with:"
    info "  ./scripts/uninstall.sh --prefix $PREFIX --build-dir $BUILD_DIR"
    exit 0
fi

# ---- fallback: GNU Make -----------------------------------------------------
if [ "$FORCE_MAKE" -eq 1 ]; then
    info "using the make fallback (--make)"
else
    info "cmake not found; falling back to make install"
fi
info "note: the make fallback installs the library, headers, and pkg-config file,"
info "      but not the CMake package files."

command -v make >/dev/null 2>&1 || die "neither cmake nor make is available"

if [ "$NO_BUILD" -eq 1 ]; then
    die "--no-build requires CMake; make install always builds"
fi

if [ "$RUN_TESTS" -eq 1 ]; then
    info "==> testing with make"
    run make -C "$ROOT" test
else
    info "==> skipping tests (--no-tests)"
fi

info "==> installing with make"
if [ -n "$DESTDIR" ]; then
    run make -C "$ROOT" install PREFIX="$PREFIX" DESTDIR="$DESTDIR"
else
    run make -C "$ROOT" install PREFIX="$PREFIX"
fi

if [ "$DRY_RUN" -eq 0 ]; then
    mkdir -p "$BUILD_DIR"
    manifest="$BUILD_DIR/install_manifest.txt"
    {
        printf '%s\n' "$PREFIX/lib/libfelpa.a"
        printf '%s\n' "$PREFIX/include/felpa/felpa.h"
        printf '%s\n' "$PREFIX/include/felpa/felpa_ios.h"
        printf '%s\n' "$PREFIX/lib/pkgconfig/felpa.pc"
    } > "$manifest"
    info "wrote $manifest"
fi

write_info
verify_install

info ""
info "Installed felpa 1.1.0 to $real_prefix (make fallback)"
info ""
info "Compile with pkg-config:"
info "  export PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig:\$PKG_CONFIG_PATH"
info "  cc app.c \$(pkg-config --cflags --libs felpa) -o app"
