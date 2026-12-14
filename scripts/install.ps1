# felpa installer for Windows (PowerShell 5.1+ / PowerShell 7+).
#
# Configures with CMake, builds the static library, optionally runs the tests,
# installs headers/library/package metadata, and writes the install info used
# by uninstall.ps1.
#
# Usage:
#   .\scripts\install.ps1
#   .\scripts\install.ps1 -Prefix "$env:LOCALAPPDATA\felpa"
#   .\scripts\install.ps1 -Prefix "C:\felpa" -Config Release
#   .\scripts\install.ps1 -Generator "MinGW Makefiles" -Prefix "$env:LOCALAPPDATA\felpa"
#
# Parameters:
#   -Prefix DIR        Install prefix (default: $env:PREFIX or %LOCALAPPDATA%\felpa)
#   -BuildDir DIR      Build directory (default: build)
#   -Config NAME       Release, Debug, RelWithDebInfo, or MinSizeRel (default: Release)
#   -Generator NAME    Optional CMake generator (e.g. "Visual Studio 17 2022")
#   -Architecture ARCH Optional CMake architecture (e.g. x64, Win32, ARM64)
#   -Jobs N            Parallel build jobs (default: CMake/MSBuild default)
#   -NoTests           Do not build or run tests
#   -WithExamples      Build examples too
#   -NoBuild           Install an existing configured build
#   -DryRun            Print commands without running them
#   -Help              Show this help
#
# DESTDIR staging is intentionally not supported by this script; install to a
# staging prefix and move it, or use CMake directly. The POSIX install.sh
# supports DESTDIR.

[CmdletBinding()]
param(
    [string]$Prefix = "",
    [string]$BuildDir = "build",
    [ValidateSet("Release", "Debug", "RelWithDebInfo", "MinSizeRel")]
    [string]$Config = "Release",
    [string]$Generator = "",
    [string]$Architecture = "",
    [int]$Jobs = 0,
    [switch]$NoTests,
    [switch]$WithExamples,
    [switch]$NoBuild,
    [switch]$DryRun,
    [switch]$Help
)

$ErrorActionPreference = "Stop"

function Show-Usage {
    $lines = Get-Content -LiteralPath $PSCommandPath
    foreach ($line in $lines[1..($lines.Count - 1)]) {
        if ($line -notmatch '^#') { break }
        $line -replace '^# ?', ''
    }
}

if ($Help) {
    Show-Usage
    exit 0
}

if ($env:DESTDIR) {
    throw "DESTDIR staging is not supported by install.ps1. Use -Prefix with a staging directory, or use CMake directly."
}

$Root = Split-Path -Parent $PSScriptRoot
if (-not (Test-Path -LiteralPath (Join-Path $Root "CMakeLists.txt"))) {
    throw "CMakeLists.txt not found in $Root"
}

if (-not $Prefix) {
    if ($env:PREFIX) {
        $Prefix = $env:PREFIX
    } elseif ($env:LOCALAPPDATA) {
        $Prefix = Join-Path $env:LOCALAPPDATA "felpa"
    } else {
        $Prefix = Join-Path $env:USERPROFILE "felpa"
    }
}

$Prefix = [System.IO.Path]::GetFullPath($Prefix).TrimEnd([char[]]@('\', '/'))
if (-not $Prefix) {
    throw "empty install prefix"
}
$rootOfPrefix = [System.IO.Path]::GetPathRoot($Prefix)
if ($Prefix -eq $rootOfPrefix.TrimEnd([char[]]@('\', '/'))) {
    throw "refusing to use a drive root as the install prefix"
}

if ([System.IO.Path]::IsPathRooted($BuildDir)) {
    $BuildFull = $BuildDir
} else {
    $BuildFull = Join-Path $Root $BuildDir
}

$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmake) {
    throw "cmake was not found on PATH. Install CMake (https://cmake.org/download/) and reopen the shell."
}

function Run-Command {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [Parameter(Mandatory = $true)][string[]]$Arguments
    )

    $display = "> $FilePath " + ($Arguments -join " ")
    Write-Host $display
    if ($DryRun) {
        return
    }

    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code $LASTEXITCODE`: $FilePath"
    }
}

Write-Host "felpa installer (Windows)"
Write-Host "  source:     $Root"
Write-Host "  prefix:     $Prefix"
Write-Host "  build dir:  $BuildFull"
Write-Host "  config:     $Config"
Write-Host "  generator:  $(if ($Generator) { $Generator } else { '(CMake default)' })"
Write-Host "  tests:      $(if ($NoTests) { 'no' } else { 'yes' })"
Write-Host "  examples:   $(if ($WithExamples) { 'yes' } else { 'no' })"
Write-Host ""

$Examples = if ($WithExamples) { "ON" } else { "OFF" }
$Tests = if ($NoTests) { "OFF" } else { "ON" }

if (-not $NoBuild) {
    $configureArgs = @(
        "-S", $Root,
        "-B", $BuildFull,
        "-DCMAKE_BUILD_TYPE=$Config",
        "-DCMAKE_INSTALL_PREFIX=$Prefix",
        "-DFELPA_BUILD_EXAMPLES=$Examples",
        "-DFELPA_BUILD_TESTS=$Tests"
    )
    if ($Generator) {
        $configureArgs += @("-G", $Generator)
    }
    if ($Architecture) {
        $configureArgs += @("-A", $Architecture)
    }

    Write-Host "==> configuring"
    Run-Command -FilePath $cmake.Source -Arguments $configureArgs

    Write-Host "==> building"
    $buildArgs = @("--build", $BuildFull, "--config", $Config)
    if ($Jobs -gt 0) {
        $buildArgs += @("--parallel", "$Jobs")
    }
    Run-Command -FilePath $cmake.Source -Arguments $buildArgs

    if (-not $NoTests) {
        Write-Host "==> testing"
        $ctest = Get-Command ctest -ErrorAction SilentlyContinue
        if (-not $ctest) {
            throw "ctest was not found on PATH; use -NoTests or install CMake's test tool."
        }
        Run-Command -FilePath $ctest.Source -Arguments @(
            "--test-dir", $BuildFull,
            "-C", $Config,
            "--output-on-failure"
        )
    } else {
        Write-Host "==> skipping tests (-NoTests)"
    }
} else {
    if (-not (Test-Path -LiteralPath (Join-Path $BuildFull "CMakeCache.txt"))) {
        throw "-NoBuild requested but $BuildFull\CMakeCache.txt does not exist."
    }
    Write-Host "==> using existing build (-NoBuild)"
}

Write-Host "==> installing"
Run-Command -FilePath $cmake.Source -Arguments @(
    "--install", $BuildFull,
    "--config", $Config,
    "--prefix", $Prefix
)

if (-not $DryRun) {
    New-Item -ItemType Directory -Force -Path $BuildFull | Out-Null
    $infoPath = Join-Path $BuildFull "felpa-install-info.txt"
    @(
        "prefix=$Prefix"
        "destdir="
        "build_type=$Config"
        "version=1.1.0"
    ) | Set-Content -LiteralPath $infoPath -Encoding UTF8
    Write-Host "wrote $infoPath"

    $manifest = Join-Path $BuildFull "install_manifest.txt"
    if (Test-Path -LiteralPath $manifest) {
        Write-Host "manifest: $manifest"
    } else {
        Write-Warning "install_manifest.txt was not found in $BuildFull; uninstall.ps1 will use its known file list."
    }

    $header = Join-Path $Prefix "include\felpa\felpa.h"
    if (-not (Test-Path -LiteralPath $header)) {
        throw "felpa.h was not found at $header after install."
    }

    $libCandidates = @(
        (Join-Path $Prefix "lib\felpa.lib"),
        (Join-Path $Prefix "lib\libfelpa.a"),
        (Join-Path $Prefix "lib64\felpa.lib"),
        (Join-Path $Prefix "lib64\libfelpa.a")
    )
    $lib = $libCandidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $lib) {
        Write-Warning "libfelpa was not found under $Prefix\lib or $Prefix\lib64"
    }
}

Write-Host ""
Write-Host "Installed felpa 1.1.0 to $Prefix"
Write-Host ""
Write-Host "Compile with CMake:"
Write-Host "  find_package(felpa 1.1 CONFIG REQUIRED)"
Write-Host "  target_link_libraries(app PRIVATE felpa::felpa)"
Write-Host "  cmake -DCMAKE_PREFIX_PATH=`"$Prefix`" ..."
Write-Host ""
Write-Host "Compile with MSVC:"
Write-Host "  cl /std:c11 /I `"$Prefix\include`" app.c `"$Prefix\lib\felpa.lib`""
Write-Host ""
Write-Host "Compile with MinGW:"
Write-Host "  cc -std=c11 -I`"$Prefix\include`" app.c -L`"$Prefix\lib`" -lfelpa -lm -lpthread -o app.exe"
Write-Host ""
Write-Host "Uninstall with:"
Write-Host "  .\scripts\uninstall.ps1 -Prefix `"$Prefix`" -BuildDir `"$BuildFull`""
exit 0
