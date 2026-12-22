# Build and install

felpa builds as a static C11 library named `libfelpa.a` (`felpa.lib` with
MSVC). This document covers the Makefile, CMake, packaging, installation,
uninstallation, and cross-compilation.

## Repository build files

| File | Purpose |
|---|---|
| `Makefile` | Fast POSIX build, tests, sanitizers, benchmark, fuzz, install |
| `CMakeLists.txt` | Portable build, CMake package export, install rules |
| `conanfile.py` | Conan 2 recipe for a static package |
| `packaging/felpa.pc.in` | pkg-config template |
| `packaging/felpaConfig.cmake.in` | CMake package config template |
| `packaging/vcpkg/ports/felpa/` | vcpkg overlay port |
| `scripts/install.sh` | Build, test, and install with CMake (POSIX) |
| `scripts/uninstall.sh` | Remove files recorded by the installer (POSIX) |
| `scripts/install.ps1` | Build, test, and install with CMake (Windows) |
| `scripts/uninstall.ps1` | Remove files recorded by the installer (Windows) |
| `scripts/install.cmd`, `scripts/uninstall.cmd` | `cmd.exe` wrappers for the PowerShell scripts |

## Makefile workflow

```sh
make                 # library + demo + opencode + editor + file manager
make test            # unit, extension, snapshot, and iOS-backend tests
make asan            # rebuild tests with ASan + UBSan and run them
make bench           # headless benchmark, 300 frames per scenario
make fuzz            # standalone input-parser fuzz driver
make static          # statically linked demo, opencode and files binaries
make install         # library, headers, pkg-config file (PREFIX/DESTDIR)
make ios             # compile iOS objects with xcrun (requires Xcode)
make clean           # remove build/
```

Useful variables:

```sh
make CC=clang CFLAGS="-O3 -g"
make test CC=gcc
make install PREFIX="$HOME/.local"
make install PREFIX=/usr DESTDIR=/tmp/stage
```

`make install` installs:

```
$PREFIX/lib/libfelpa.a
$PREFIX/include/felpa/felpa.h
$PREFIX/include/felpa/felpa_ios.h
$PREFIX/lib/pkgconfig/felpa.pc
```

It does **not** install CMake package files. Use the CMake install (or
`scripts/install.sh`) if you want `find_package(felpa CONFIG)` to work.

`make` builds `build/felpa`, the editor example. `make build/felpa` builds
only that target.

## CMake workflow

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$HOME/.local"
```

### Options

| Option | Default | Meaning |
|---|---|---|
| `FELPA_BUILD_EXAMPLES` | `ON` | Build `demo`, `opencode`, and `felpa_editor` |
| `FELPA_BUILD_TESTS` | `ON` | Build and register the test executables |
| `FELPA_SANITIZE` | `OFF` | Compile the library with ASan/UBSan (non-MSVC) |
| `CMAKE_INSTALL_PREFIX` | platform default | Install prefix |
| `BUILD_SHARED_LIBS` | ignored | The target is always static |

### Targets

| Target | Output | Notes |
|---|---|---|
| `felpa` | `libfelpa.a` | Static library, exported as `felpa::felpa` after install |
| `demo` | `demo` | Showcase dashboard |
| `opencode` | `opencode` | OpenCode-style UI demo |
| `felpa_editor` | `felpa` | Editor; output name is `felpa` |
| `test_felpa` | `test_felpa` | 39 unit tests, about 112k checks |
| `test_ext` | `test_ext` | 24 extension tests |
| `test_snapshot` | `test_snapshot` | Golden text snapshots |
| `test_ios` | `test_ios` | iOS backend exercised on a POSIX host |

CTest test names are `unit`, `ext`, `snapshot`, and `ios`.

### Install layout

```
$PREFIX/lib/libfelpa.a
$PREFIX/include/felpa/felpa.h
$PREFIX/include/felpa/felpa_ios.h
$PREFIX/lib/cmake/felpa/felpaConfig.cmake
$PREFIX/lib/cmake/felpa/felpaConfigVersion.cmake
$PREFIX/lib/cmake/felpa/felpaTargets.cmake
$PREFIX/lib/pkgconfig/felpa.pc
```

### Consuming the installed package

CMake:

```cmake
find_package(felpa 1.1 CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE felpa::felpa)
```

If the package is in a non-standard prefix, point CMake at it:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local"
```

pkg-config:

```sh
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig:$PKG_CONFIG_PATH"
pkg-config --cflags --libs felpa
# -I/home/me/.local/include -L/home/me/.local/lib -lfelpa -lm -lpthread
```

### Consuming a source checkout

```cmake
add_subdirectory(external/felpa-tui)
target_link_libraries(myapp PRIVATE felpa)
```

The in-tree target does not have the `felpa::` namespace; the installed
export does.

## Install script

`scripts/install.sh` configures, builds, tests, and installs with CMake. It is
intended for local prefixes and system prefixes alike, and honors `DESTDIR`
for packaging.

```sh
./scripts/install.sh
./scripts/install.sh --prefix "$HOME/.local"
./scripts/install.sh --prefix /usr --build-dir build-release
sudo ./scripts/install.sh --prefix /usr/local
DESTDIR=/tmp/pkg ./scripts/install.sh --prefix /usr
```

### Options

| Option | Default | Meaning |
|---|---|---|
| `-p`, `--prefix DIR` | `$PREFIX` or `/usr/local` | Installation prefix |
| `-b`, `--build-dir DIR` | `build` | CMake build directory (relative to the repo) |
| `-j`, `--jobs N` | detected CPU count | Parallel build jobs |
| `--debug` | off | Configure a `Debug` build |
| `--no-tests` | off | Do not build or run the test suite |
| `--with-examples` | off | Build examples too (installs nothing extra) |
| `--no-build` | off | Install an existing configured build without rebuilding |
| `--make` | off | Force the `make install` fallback even if CMake is available |
| `--dry-run` | off | Print commands instead of running them |
| `-h`, `--help` | | Show usage |

The script writes CMake's `install_manifest.txt` into the build directory.
`scripts/uninstall.sh` reads that manifest to remove exactly what was
installed. Keep the build directory if you plan to uninstall later.

If CMake is not available, the installer falls back to `make install`, which
installs the library, headers, and pkg-config file but not the CMake package
files.

### What the installer verifies

- CMake version is at least 3.13.
- The build completes.
- CTest passes unless `--no-tests` was given.
- The expected library, headers, and package metadata exist after install.

A failed test aborts the install. Use `--no-tests` only when you intentionally
want to install an untested build.

## Uninstall script

```sh
./scripts/uninstall.sh --prefix "$HOME/.local"
./scripts/uninstall.sh --prefix /usr/local --dry-run
./scripts/uninstall.sh --prefix /usr/local --yes
./scripts/uninstall.sh --prefix /usr/local --build-dir build-release --yes
```

### Options

| Option | Default | Meaning |
|---|---|---|
| `-p`, `--prefix DIR` | `$PREFIX` or `/usr/local` | Prefix used at install time |
| `-b`, `--build-dir DIR` | `build` | Build directory containing `install_manifest.txt` |
| `-n`, `--dry-run` | off | Print what would be removed |
| `-y`, `--yes` | off | Do not ask for confirmation |
| `--keep-dirs` | off | Remove files but leave empty directories |
| `--destdir DIR` | `$DESTDIR` or empty | Staging root used at install time |
| `-h`, `--help` | | Show usage |

Behavior:

1. If `install_manifest.txt` exists, every recorded path is removed after a
   safety check that it lies under the prefix (or under `DESTDIR` + prefix).
2. If no manifest exists, the script removes the known felpa files:
   `lib/libfelpa.a` (or `felpa.lib`), both public headers, `felpa.pc`, and
   the CMake package files. It does not touch unrelated files.
3. Empty installation directories are pruned with `rmdir` unless
   `--keep-dirs` is set. Non-empty directories are left alone.
4. The script refuses to remove `/`, an empty path, or a path outside the
   prefix.

There is no way to recover files removed by the uninstaller. Use `--dry-run`
first when the prefix contains other software.

### Manual uninstall

If you installed with CMake and still have the build directory:

```sh
xargs -r rm -v < build/install_manifest.txt
```

Then remove empty directories under the prefix if you wish. If you installed
with `make install`, remove the four known paths listed in the Makefile
section above.

## Windows install and uninstall scripts

`scripts/install.ps1` is the Windows counterpart of `install.sh`. It uses
CMake (Visual Studio, Ninja, or MinGW Makefiles) and installs the same
library, headers, CMake package files, and pkg-config file.

```powershell
.\scripts\install.ps1
.\scripts\install.ps1 -Prefix "$env:LOCALAPPDATA\felpa"
.\scripts\install.ps1 -Prefix "C:\felpa" -Config Release
.\scripts\install.ps1 -Prefix "C:\felpa" -Generator "Visual Studio 17 2022" -Architecture x64
.\scripts\install.ps1 -Prefix "C:\felpa" -Generator "MinGW Makefiles"
```

The default prefix is `%LOCALAPPDATA%\felpa`, which does not require
administrator rights. Pass a different `-Prefix` if you prefer
`C:\Program Files\felpa`.

### `install.ps1` options

| Option | Default | Meaning |
|---|---|---|
| `-Prefix DIR` | `$env:PREFIX` or `%LOCALAPPDATA%\felpa` | Installation prefix |
| `-BuildDir DIR` | `build` | CMake build directory (relative to the repo) |
| `-Config NAME` | `Release` | `Release`, `Debug`, `RelWithDebInfo`, or `MinSizeRel` |
| `-Generator NAME` | CMake default | CMake generator |
| `-Architecture ARCH` | generator default | CMake `-A` architecture such as `x64`, `Win32`, `ARM64` |
| `-Jobs N` | CMake/MSBuild default | Parallel build jobs |
| `-NoTests` | off | Do not build or run tests |
| `-WithExamples` | off | Build examples too |
| `-NoBuild` | off | Install an existing configured build |
| `-DryRun` | off | Print commands instead of running them |
| `-Help` | | Show usage |

The script checks that CMake is on `PATH`, requires the build to succeed,
runs `ctest` unless `-NoTests` is given, installs with
`cmake --install`, and writes `build\felpa-install-info.txt` for the
uninstaller. It also verifies that `include\felpa\felpa.h` exists and reports
whether `lib\felpa.lib` or `lib\libfelpa.a` was installed.

`cmd.exe` users can use the wrapper:

```bat
scripts\install.cmd -Prefix "%LOCALAPPDATA%\felpa"
```

### `uninstall.ps1`

```powershell
.\scripts\uninstall.ps1
.\scripts\uninstall.ps1 -Prefix "$env:LOCALAPPDATA\felpa"
.\scripts\uninstall.ps1 -Prefix "C:\felpa" -DryRun
.\scripts\uninstall.ps1 -Prefix "C:\felpa" -Yes
```

| Option | Default | Meaning |
|---|---|---|
| `-Prefix DIR` | install info, `$env:PREFIX`, or `%LOCALAPPDATA%\felpa` | Prefix used at install time |
| `-BuildDir DIR` | `build` | Directory containing `install_manifest.txt` |
| `-KeepDirs` | off | Remove files but leave empty directories |
| `-DryRun` | off | Print what would be removed |
| `-Yes` | off | Do not ask for confirmation |
| `-Help` | | Show usage |

It reads the CMake manifest, verifies every path is under the prefix, removes
only regular files, and deletes empty package directories. If the manifest is
missing, it falls back to the known felpa file list (`felpa.lib` or
`libfelpa.a`, both headers, `felpa.pc`, and the CMake package files).

`DESTDIR` staging is not supported by the Windows scripts. Install to a
staging prefix and move the tree, or invoke CMake directly if you need CMake's
`DESTDIR` behavior.

`cmd.exe` wrapper:

```bat
scripts\uninstall.cmd -Prefix "%LOCALAPPDATA%\felpa" -Yes
```

## Static linking

The library is static. Linking `libfelpa.a` into your executable is the
default. To produce a fully static demo on Linux:

```sh
make static
./build/demo-static
bin/felpa-files      # stripped, statically linked file manager
```

For your own program:

```sh
cc -std=c11 -O2 -static myapp.c -Iinclude build/libfelpa.a -lm -lpthread -o myapp
```

A fully static binary still needs a terminal at runtime. Static linking does
not change terminal behavior.

## Conan

A Conan 2 recipe is provided. It builds a static package, disables examples
and tests, and exports the CMake target `felpa::felpa`.

```sh
conan create . --build=missing
```

Consumer `conanfile.txt`:

```ini
[requires]
felpa/1.1.0

[generators]
CMakeDeps
CMakeToolchain
```

Then in CMake:

```cmake
find_package(felpa CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE felpa::felpa)
```

The recipe is provided as-is; the CI matrix does not run Conan.

## vcpkg

An overlay port lives in `packaging/vcpkg/ports/felpa`. It builds from the
repository checkout rather than a downloaded archive:

```sh
vcpkg install felpa --overlay-ports=/path/to/felpa-tui/packaging/vcpkg/ports
```

Consumer:

```cmake
find_package(felpa CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE felpa::felpa)
```

The port is untested in the development sandbox; vcpkg is not installed there.

## Cross-compilation

### Windows

CMake with MSVC:

```bat
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

MinGW works with the normal CMake flow. `CMakeLists.txt` selects
`src/platform/win32.c` automatically on `WIN32`. No `m` or pthreads are
linked.

### Android (NDK)

```sh
cmake -S . -B build-android \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-24
cmake --build build-android
```

The core is portable C11 and uses the POSIX backend. At runtime the app needs
a terminal emulator with VT100 support (Termux or your own terminal surface).

### iOS

Cross-compile the static library:

```sh
cmake -S . -B build-ios \
  -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DFELPA_BUILD_EXAMPLES=OFF \
  -DFELPA_BUILD_TESTS=OFF
cmake --build build-ios
```

iOS has no pty. Build `src/platform/ios.c` and use `felpa_ios.h`:

1. Call `fp_ios_set_output(fn, ctx)` before `fp_app_run`.
2. Call `fp_ios_set_size(cols, rows)` whenever the surface size changes.
3. Forward input bytes with `fp_ios_input(bytes, n)`.
4. Call `fp_ios_close()` when the surface goes away; `fp_app_run` returns.
5. Write the captured ANSI bytes into your terminal view.

See [Platforms: iOS](11-platforms.md#ios) for a complete host skeleton.

### macOS and BSDs

No special flags. Use `make` or CMake with the POSIX backend. The CI matrix
builds with GCC and Clang on Ubuntu and macOS, and runs the tests on FreeBSD.

### Cross-compiling with zig

The project is plain C11 and can be built with `zig cc` if you need a
cross-toolchain:

```sh
CC="zig cc -target x86_64-windows-gnu" cmake -S . -B build-win
```

Adjust the target for your platform. The Windows backend requires the Windows
SDK headers that `zig cc` provides.

## C++ consumers

Include the header normally:

```cpp
extern "C" {
#include "felpa/felpa.h"
}
```

The header already has `extern "C"` guards, so a plain `#include` is also
correct. Compile the library as C, then link it into the C++ program. Widget
callbacks are C function pointers; capture state through the `ctx` parameter
or file-scope variables, not through non-static member functions.

## Build troubleshooting

| Problem | Fix |
|---|---|
| `'pow' undeclared` or math link errors | Add `-lm` |
| pthread link errors | Add `-lpthread` or `Threads::Threads` |
| CMake cannot find package | Set `CMAKE_PREFIX_PATH` or `felpa_DIR` |
| pkg-config cannot find package | Add `$PREFIX/lib/pkgconfig` to `PKG_CONFIG_PATH` |
| `install` fails with permissions | Use `sudo`, or install to `$HOME/.local` |
| Uninstall removed nothing | Check `--build-dir`; the manifest is written there |
| MSVC warning about C11 | Use `/std:c11`; the library targets C11 |
