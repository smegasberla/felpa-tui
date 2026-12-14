#!/bin/sh
# felpa uninstaller (POSIX).
#
# Removes the files recorded by scripts/install.sh (CMake's install_manifest.txt
# or the make fallback manifest) and then prunes empty package directories.
#
# Usage:
#   ./scripts/uninstall.sh --prefix "$HOME/.local"
#   ./scripts/uninstall.sh --prefix /usr/local --dry-run
#   sudo ./scripts/uninstall.sh --prefix /usr/local --yes
#
# Options:
#   -p, --prefix DIR     Prefix used at install time (default: info file, $PREFIX, /usr/local)
#   -b, --build-dir DIR  Build directory with install_manifest.txt (default: build)
#   -d, --destdir DIR    Staging root used at install time (default: info file, $DESTDIR)
#   -n, --dry-run        Print what would be removed
#   -y, --yes            Do not ask for confirmation
#       --keep-dirs      Leave empty directories in place
#   -h, --help           Show this help
#
# Safety:
#   - Only files recorded in the manifest (or the known felpa files) are removed.
#   - Every manifest path must lie under the prefix.
#   - Directories are removed only with rmdir, so non-empty directories survive.
#   - Use --dry-run first if the prefix contains other software.

set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)

PREFIX_ARG=
BUILD_DIR=build
DESTDIR_ARG=
DRY_RUN=0
YES=0
KEEP_DIRS=0

usage() {
    awk 'NR > 1 { if ($0 !~ /^#/) exit; sub(/^# ?/, ""); print }' "$0"
    exit 0
}

die() {
    printf 'uninstall.sh: error: %s\n' "$*" >&2
    exit 1
}

info() {
    printf '%s\n' "$*"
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
        -d|--destdir)
            [ "$#" -ge 2 ] || die "$1 needs a value"
            DESTDIR_ARG=$2
            shift 2
            ;;
        -n|--dry-run)
            DRY_RUN=1
            shift
            ;;
        -y|--yes)
            YES=1
            shift
            ;;
        --keep-dirs)
            KEEP_DIRS=1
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

case "$BUILD_DIR" in
    /*) ;;
    *) BUILD_DIR="$ROOT/$BUILD_DIR" ;;
esac

info_get() {
    key=$1
    file=$BUILD_DIR/felpa-install-info.txt
    [ -f "$file" ] || return 0
    sed -n "s/^$key=//p" "$file" | head -n 1
}

PREFIX=${PREFIX_ARG:-${PREFIX:-}}
if [ -z "$PREFIX" ]; then
    PREFIX=$(info_get prefix)
fi
if [ -z "$PREFIX" ]; then
    PREFIX=/usr/local
fi
case "$PREFIX" in
    /*) ;;
    *) PREFIX=$PWD/$PREFIX ;;
esac
if [ "$PREFIX" != "/" ]; then
    PREFIX=${PREFIX%/}
fi
[ "$PREFIX" != "/" ] || die "refusing to uninstall with / as the prefix"
[ -n "$PREFIX" ] || die "empty install prefix"

DESTDIR=${DESTDIR_ARG:-${DESTDIR:-}}
if [ -z "$DESTDIR" ]; then
    DESTDIR=$(info_get destdir)
fi
if [ -n "$DESTDIR" ]; then
    DESTDIR=${DESTDIR%/}
fi

real_prefix=$PREFIX
if [ -n "$DESTDIR" ]; then
    real_prefix=$DESTDIR$PREFIX
fi

manifest=$BUILD_DIR/install_manifest.txt
use_manifest=0
if [ -f "$manifest" ] && [ -s "$manifest" ]; then
    use_manifest=1
fi

info "felpa uninstaller"
info "  prefix:    $PREFIX"
if [ -n "$DESTDIR" ]; then
    info "  DESTDIR:   $DESTDIR"
    info "  removing:  $real_prefix"
fi
info "  build dir: $BUILD_DIR"
if [ "$use_manifest" -eq 1 ]; then
    info "  manifest:  $manifest"
else
    info "  manifest:  (missing; using the known felpa file list)"
fi
info ""

if [ "$DRY_RUN" -eq 0 ] && [ "$YES" -eq 0 ]; then
    if [ ! -t 0 ]; then
        die "refusing to remove files without confirmation; use --yes"
    fi
    printf 'Remove felpa files under %s? [y/N] ' "$real_prefix"
    read -r answer || answer=
    case "$answer" in
        y|Y|yes|YES) ;;
        *) info "aborted"; exit 0 ;;
    esac
fi

removed_files=0
skipped_files=0

under_prefix() {
    case "$1" in
        "$PREFIX"|"$PREFIX"/*) return 0 ;;
        *) return 1 ;;
    esac
}

remove_path() {
    prefix_path=$1

    # If the manifest already includes DESTDIR, accept it; otherwise prepend.
    case "$prefix_path" in
        "$DESTDIR"/*) actual=$prefix_path ;;
        *) actual=$DESTDIR$prefix_path ;;
    esac

    if [ ! -d "$actual" ] && { [ -e "$actual" ] || [ -L "$actual" ]; }; then
        if [ "$DRY_RUN" -eq 1 ]; then
            printf 'would remove %s\n' "$actual"
        else
            rm -f "$actual"
            printf 'removed %s\n' "$actual"
        fi
        removed_files=$((removed_files + 1))
    else
        if [ -d "$actual" ]; then
            printf 'skip (directory): %s\n' "$actual"
        else
            printf 'skip (missing): %s\n' "$actual"
        fi
        skipped_files=$((skipped_files + 1))
    fi
}

remove_manifest_path() {
    raw=$1
    [ -n "$raw" ] || return 0

    check=$raw
    if [ -n "$DESTDIR" ]; then
        case "$check" in
            "$DESTDIR"/*) check=${check#"$DESTDIR"} ;;
        esac
    fi

    if ! under_prefix "$check"; then
        printf 'skip (outside prefix): %s\n' "$raw" >&2
        skipped_files=$((skipped_files + 1))
        return 0
    fi
    if [ "$check" = "$PREFIX" ]; then
        printf 'skip (the prefix itself): %s\n' "$raw"
        skipped_files=$((skipped_files + 1))
        return 0
    fi
    remove_path "$raw"
}

if [ "$use_manifest" -eq 1 ]; then
    while IFS= read -r path || [ -n "$path" ]; do
        remove_manifest_path "$path"
    done < "$manifest"
else
    # Known files from Makefile install and CMake install.
    known_list=$(cat <<EOF
$PREFIX/lib/libfelpa.a
$PREFIX/lib/felpa.lib
$PREFIX/lib64/libfelpa.a
$PREFIX/lib64/felpa.lib
$PREFIX/include/felpa/felpa.h
$PREFIX/include/felpa/felpa_ios.h
$PREFIX/lib/pkgconfig/felpa.pc
$PREFIX/lib64/pkgconfig/felpa.pc
$PREFIX/lib/cmake/felpa/felpaConfig.cmake
$PREFIX/lib/cmake/felpa/felpaConfigVersion.cmake
$PREFIX/lib/cmake/felpa/felpaTargets.cmake
$PREFIX/lib/cmake/felpa/felpaTargets-noconfig.cmake
$PREFIX/lib64/cmake/felpa/felpaConfig.cmake
$PREFIX/lib64/cmake/felpa/felpaConfigVersion.cmake
$PREFIX/lib64/cmake/felpa/felpaTargets.cmake
$PREFIX/lib64/cmake/felpa/felpaTargets-noconfig.cmake
EOF
)
    old_ifs=$IFS
    IFS='
'
    for path in $known_list; do
        remove_manifest_path "$path"
    done
    IFS=$old_ifs

    # Multi-config or older CMake may produce felpaTargets-<config>.cmake.
    for dir in "$PREFIX/lib/cmake/felpa" "$PREFIX/lib64/cmake/felpa"; do
        [ -d "$dir" ] || continue
        for path in "$dir"/felpaTargets-*.cmake; do
            [ -e "$path" ] || [ -L "$path" ] || continue
            remove_manifest_path "$path"
        done
    done
fi

if [ "$KEEP_DIRS" -eq 0 ]; then
    prune_dir() {
        dir=$1
        [ -d "$dir" ] || return 0
        if [ "$DRY_RUN" -eq 1 ]; then
            printf 'would remove empty directory %s\n' "$dir"
            return 0
        fi
        if rmdir "$dir" 2>/dev/null; then
            printf 'removed empty directory %s\n' "$dir"
        fi
    }

    for sub in \
        include/felpa \
        lib/cmake/felpa \
        lib/pkgconfig \
        lib64/cmake/felpa \
        lib64/pkgconfig \
        bin
    do
        prune_dir "$real_prefix/$sub"
    done
    # Remove the now-empty intermediate cmake directories, but leave standard
    # include/lib/bin directories alone.
    prune_dir "$real_prefix/lib/cmake"
    prune_dir "$real_prefix/lib64/cmake"
fi

info ""
if [ "$DRY_RUN" -eq 1 ]; then
    info "dry run: $removed_files file(s) would be removed, $skipped_files skipped"
else
    info "uninstall complete: $removed_files file(s) removed, $skipped_files skipped"
fi
info "Install info and the build directory were not deleted."
info "Remove $BUILD_DIR yourself if you no longer need it."
