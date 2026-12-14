# felpa uninstaller for Windows (PowerShell 5.1+ / PowerShell 7+).
#
# Removes the files recorded by install.ps1 (CMake's install_manifest.txt) and
# then prunes empty package directories. If no manifest exists, it removes the
# known felpa files.
#
# Usage:
#   .\scripts\uninstall.ps1
#   .\scripts\uninstall.ps1 -Prefix "$env:LOCALAPPDATA\felpa"
#   .\scripts\uninstall.ps1 -Prefix "C:\felpa" -DryRun
#   .\scripts\uninstall.ps1 -Prefix "C:\felpa" -Yes
#
# Parameters:
#   -Prefix DIR      Prefix used at install time (default: install info, $env:PREFIX, %LOCALAPPDATA%\felpa)
#   -BuildDir DIR    Build directory with install_manifest.txt (default: build)
#   -KeepDirs        Leave empty directories in place
#   -DryRun          Print what would be removed
#   -Yes             Do not ask for confirmation
#   -Help            Show this help
#
# Only files under the prefix are removed. Directories are removed only when
# they are empty. Use -DryRun first when the prefix contains other software.

[CmdletBinding()]
param(
    [string]$Prefix = "",
    [string]$BuildDir = "build",
    [switch]$KeepDirs,
    [switch]$DryRun,
    [switch]$Yes,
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

$Root = Split-Path -Parent $PSScriptRoot

if ([System.IO.Path]::IsPathRooted($BuildDir)) {
    $BuildFull = $BuildDir
} else {
    $BuildFull = Join-Path $Root $BuildDir
}

$info = @{}
$infoPath = Join-Path $BuildFull "felpa-install-info.txt"
if (Test-Path -LiteralPath $infoPath) {
    foreach ($line in Get-Content -LiteralPath $infoPath) {
        if ($line -match '^([^=]+)=(.*)$') {
            $info[$matches[1]] = $matches[2]
        }
    }
}

if (-not $Prefix) {
    if ($info.ContainsKey("prefix") -and $info["prefix"]) {
        $Prefix = $info["prefix"]
    } elseif ($env:PREFIX) {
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
    throw "refusing to uninstall with a drive root as the prefix"
}

$manifest = Join-Path $BuildFull "install_manifest.txt"
$useManifest = (Test-Path -LiteralPath $manifest) -and ((Get-Item -LiteralPath $manifest).Length -gt 0)

Write-Host "felpa uninstaller (Windows)"
Write-Host "  prefix:    $Prefix"
Write-Host "  build dir: $BuildFull"
if ($useManifest) {
    Write-Host "  manifest:  $manifest"
} else {
    Write-Host "  manifest:  (missing; using the known felpa file list)"
}
Write-Host ""

if (-not $DryRun -and -not $Yes) {
    if ([Console]::IsInputRedirected) {
        throw "refusing to remove files without confirmation; use -Yes"
    }
    $answer = Read-Host "Remove felpa files under $Prefix? [y/N]"
    if ($answer -notmatch '^(y|yes)$') {
        Write-Host "aborted"
        exit 0
    }
}

$removed = 0
$skipped = 0
$prefixWithSep = $Prefix.TrimEnd([char[]]@('\', '/')) + [System.IO.Path]::DirectorySeparatorChar

function Test-UnderPrefix {
    param([string]$Path)
    $full = [System.IO.Path]::GetFullPath($Path).TrimEnd([char[]]@('\', '/'))
    $p = $Prefix.TrimEnd([char[]]@('\', '/'))
    return $full.Equals($p, [System.StringComparison]::OrdinalIgnoreCase) -or
           $full.StartsWith($prefixWithSep, [System.StringComparison]::OrdinalIgnoreCase)
}

function Remove-FelpaPath {
    param([string]$Path)

    if (-not $Path) {
        return
    }

    $full = [System.IO.Path]::GetFullPath($Path)

    if (-not (Test-UnderPrefix $full)) {
        Write-Warning "skip (outside prefix): $full"
        $script:skipped++
        return
    }

    $p = $Prefix.TrimEnd([char[]]@('\', '/'))
    $fullTrim = $full.TrimEnd([char[]]@('\', '/'))
    if ($fullTrim.Equals($p, [System.StringComparison]::OrdinalIgnoreCase)) {
        Write-Host "skip (the prefix itself): $full"
        $script:skipped++
        return
    }

    if (Test-Path -LiteralPath $full -PathType Leaf) {
        if ($DryRun) {
            Write-Host "would remove $full"
        } else {
            Remove-Item -LiteralPath $full -Force
            Write-Host "removed $full"
        }
        $script:removed++
    } elseif (Test-Path -LiteralPath $full -PathType Container) {
        Write-Host "skip (directory): $full"
        $script:skipped++
    } else {
        Write-Host "skip (missing): $full"
        $script:skipped++
    }
}

if ($useManifest) {
    foreach ($line in Get-Content -LiteralPath $manifest) {
        if ($line -and $line.Trim()) {
            Remove-FelpaPath $line.Trim()
        }
    }
} else {
    $known = @(
        (Join-Path $Prefix "lib\felpa.lib"),
        (Join-Path $Prefix "lib\libfelpa.a"),
        (Join-Path $Prefix "lib64\felpa.lib"),
        (Join-Path $Prefix "lib64\libfelpa.a"),
        (Join-Path $Prefix "include\felpa\felpa.h"),
        (Join-Path $Prefix "include\felpa\felpa_ios.h"),
        (Join-Path $Prefix "lib\pkgconfig\felpa.pc"),
        (Join-Path $Prefix "lib64\pkgconfig\felpa.pc"),
        (Join-Path $Prefix "lib\cmake\felpa\felpaConfig.cmake"),
        (Join-Path $Prefix "lib\cmake\felpa\felpaConfigVersion.cmake"),
        (Join-Path $Prefix "lib\cmake\felpa\felpaTargets.cmake"),
        (Join-Path $Prefix "lib\cmake\felpa\felpaTargets-noconfig.cmake"),
        (Join-Path $Prefix "lib\cmake\felpa\felpaTargets-debug.cmake"),
        (Join-Path $Prefix "lib\cmake\felpa\felpaTargets-release.cmake"),
        (Join-Path $Prefix "lib64\cmake\felpa\felpaConfig.cmake"),
        (Join-Path $Prefix "lib64\cmake\felpa\felpaConfigVersion.cmake"),
        (Join-Path $Prefix "lib64\cmake\felpa\felpaTargets.cmake"),
        (Join-Path $Prefix "lib64\cmake\felpa\felpaTargets-noconfig.cmake"),
        (Join-Path $Prefix "lib64\cmake\felpa\felpaTargets-debug.cmake"),
        (Join-Path $Prefix "lib64\cmake\felpa\felpaTargets-release.cmake")
    )
    foreach ($path in $known) {
        Remove-FelpaPath $path
    }

    foreach ($dir in @(
        (Join-Path $Prefix "lib\cmake\felpa"),
        (Join-Path $Prefix "lib64\cmake\felpa")
    )) {
        if (Test-Path -LiteralPath $dir -PathType Container) {
            Get-ChildItem -LiteralPath $dir -Filter "felpaTargets-*.cmake" -File -ErrorAction SilentlyContinue |
                ForEach-Object { Remove-FelpaPath $_.FullName }
        }
    }
}

if (-not $KeepDirs) {
    $prune = @(
        (Join-Path $Prefix "include\felpa"),
        (Join-Path $Prefix "lib\cmake\felpa"),
        (Join-Path $Prefix "lib\pkgconfig"),
        (Join-Path $Prefix "lib64\cmake\felpa"),
        (Join-Path $Prefix "lib64\pkgconfig"),
        (Join-Path $Prefix "lib\cmake"),
        (Join-Path $Prefix "lib64\cmake")
    )
    foreach ($dir in $prune) {
        if (-not (Test-Path -LiteralPath $dir -PathType Container)) {
            continue
        }
        try {
            $children = @(Get-ChildItem -LiteralPath $dir -Force -ErrorAction Stop)
            if ($children.Count -eq 0) {
                if ($DryRun) {
                    Write-Host "would remove empty directory $dir"
                } else {
                    [System.IO.Directory]::Delete($dir, $false)
                    Write-Host "removed empty directory $dir"
                }
            }
        } catch {
            # Non-empty or in use: leave it.
        }
    }
}

Write-Host ""
if ($DryRun) {
    Write-Host "dry run: $removed file(s) would be removed, $skipped skipped"
} else {
    Write-Host "uninstall complete: $removed file(s) removed, $skipped skipped"
}
Write-Host "Install info and the build directory were not deleted."
Write-Host "Remove $BuildFull yourself if you no longer need it."
