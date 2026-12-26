<#
.SYNOPSIS
    DEADFALL - Quarantine Sector 07 (Unreal Engine 5 Edition): 1-click setup and launcher.

.DESCRIPTION
    1. Detects the newest installed Unreal Engine 5.x and patches "EngineAssociation" in Deadfall.uproject.
    2. Compiles the DeadfallEditor C++ target (Win64 Development).
    3. Imports RawAssets and assembles the Sector 07 map via Scripts\setup_deadfall.py.
    4. Opens the Unreal Editor on /Game/Deadfall/Maps/Sector07_Main.

    Works on Windows PowerShell 5.1 and PowerShell 7+. This file is intentionally pure ASCII.

.PARAMETER SkipBuild
    Skip the C++ compile step.

.PARAMETER SkipImport
    Never run the asset import / map assembly step.

.PARAMETER ForceImport
    Re-run the asset import / map assembly even if Sector07_Main.umap already exists.

.PARAMETER NoLaunch
    Do everything except opening the Unreal Editor at the end.

.PARAMETER EnginePath
    Explicit engine root, e.g. "D:\Epic Games\UE_5.6". Disables auto-detection.

.EXAMPLE
    .\setup_and_launch.ps1

.EXAMPLE
    .\setup_and_launch.ps1 -ForceImport -EnginePath "D:\Epic Games\UE_5.6"
#>
[CmdletBinding()]
param(
    [switch]$SkipBuild,
    [switch]$SkipImport,
    [switch]$ForceImport,
    [switch]$NoLaunch,
    [string]$EnginePath = ''
)

$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

# ---------------------------------------------------------------------------
# Paths and constants
# ---------------------------------------------------------------------------
$ProjectRoot = $PSScriptRoot
$ProjectPath = Join-Path $ProjectRoot 'Deadfall.uproject'
$ScriptPath  = Join-Path $ProjectRoot 'Scripts\setup_deadfall.py'
$RawAssets   = Join-Path $ProjectRoot 'RawAssets'
$MapPath     = Join-Path $ProjectRoot 'Content\Deadfall\Maps\Sector07_Main.umap'
$ModuleDll   = Join-Path $ProjectRoot 'Binaries\Win64\UnrealEditor-Deadfall.dll'
$ImportLog   = Join-Path $ProjectRoot 'Saved\Logs\Deadfall.log'
$MapAsset    = '/Game/Deadfall/Maps/Sector07_Main'
$MinSupportedMinor = 4

$InstallRoots = @(
    'C:\Program Files\Epic Games',
    'D:\Program Files\Epic Games',
    'E:\Program Files\Epic Games',
    'C:\Epic Games',
    'D:\Epic Games',
    'E:\Epic Games'
)

$RegistryPatterns = @(
    'HKLM:\SOFTWARE\EpicGames\Unreal Engine\*',
    'HKCU:\SOFTWARE\EpicGames\Unreal Engine\*'
)

$RequiredEngineFiles = @(
    'Engine\Build\BatchFiles\Build.bat',
    'Engine\Binaries\Win64\UnrealEditor-Cmd.exe',
    'Engine\Binaries\Win64\UnrealEditor.exe'
)

# ---------------------------------------------------------------------------
# Console helpers
# ---------------------------------------------------------------------------
function Write-Step([string]$Index, [string]$Title) {
    Write-Host ''
    Write-Host ('=' * 72) -ForegroundColor DarkCyan
    Write-Host " [$Index/3] $Title" -ForegroundColor Cyan
    Write-Host ('=' * 72) -ForegroundColor DarkCyan
}

function Write-Info([string]$Message) { Write-Host "  $Message" -ForegroundColor Gray }
function Write-Ok([string]$Message)   { Write-Host "  [OK]   $Message" -ForegroundColor Green }
function Write-Skip([string]$Message) { Write-Host "  [SKIP] $Message" -ForegroundColor DarkYellow }
function Write-Warn([string]$Message) { Write-Host "  [WARN] $Message" -ForegroundColor Yellow }
function Write-Fail([string]$Message) { Write-Host "  [FAIL] $Message" -ForegroundColor Red }

function Format-Elapsed([System.Diagnostics.Stopwatch]$Stopwatch) {
    $elapsed = $Stopwatch.Elapsed
    return ('{0}m {1:00}s' -f [int][math]::Floor($elapsed.TotalMinutes), $elapsed.Seconds)
}

function Write-BuildHint {
    Write-Host ''
    Write-Host '  The C++ build needs a working MSVC toolchain. Check that you have:' -ForegroundColor Yellow
    Write-Host '    1. Visual Studio 2022 (Community is fine) with the workload' -ForegroundColor Yellow
    Write-Host '       "Game development with C++"' -ForegroundColor Yellow
    Write-Host '    2. A Windows 10/11 SDK (tick it in the same workload, right-hand panel)' -ForegroundColor Yellow
    Write-Host '  Install or modify via the Visual Studio Installer, then run this script again.' -ForegroundColor Yellow
    Write-Host '  Already built once? Re-run with -SkipBuild to go straight to import/launch.' -ForegroundColor Yellow
    Write-Host ''
}

# ---------------------------------------------------------------------------
# Engine detection
# ---------------------------------------------------------------------------
function Resolve-EngineRoot([string]$Path) {
    if (-not $Path) { return $null }
    $candidate = $Path.Trim().Trim('"')
    if ($candidate.Length -gt 3) { $candidate = $candidate.TrimEnd('\', '/') }
    if (-not (Test-Path -LiteralPath $candidate -PathType Container)) { return $null }
    $candidate = (Resolve-Path -LiteralPath $candidate).ProviderPath
    if ($candidate.Length -gt 3) { $candidate = $candidate.TrimEnd('\', '/') }

    # Tolerate being handed "...\UE_5.x\Engine" instead of "...\UE_5.x".
    $leaf = Split-Path -Leaf $candidate
    if (($leaf -ieq 'Engine') -and (Test-Path -LiteralPath (Join-Path $candidate 'Build\BatchFiles') -PathType Container)) {
        $candidate = Split-Path -Parent $candidate
    }
    return $candidate
}

function Get-EngineVersion([string]$Root) {
    # Build.version is authoritative; the folder name is only a fallback.
    $versionFile = Join-Path $Root 'Engine\Build\Build.version'
    if (Test-Path -LiteralPath $versionFile -PathType Leaf) {
        try {
            $json = [System.IO.File]::ReadAllText($versionFile) | ConvertFrom-Json
            return [System.Version]::new([int]$json.MajorVersion, [int]$json.MinorVersion, [int]$json.PatchVersion)
        } catch {
            # Fall through to the folder-name fallback.
        }
    }
    $leaf = Split-Path -Leaf $Root
    if ($leaf -match '^UE_(\d+)\.(\d+)') {
        return [System.Version]::new([int]$Matches[1], [int]$Matches[2], 0)
    }
    return $null
}

function Get-MissingEngineFiles([string]$Root) {
    foreach ($relative in $RequiredEngineFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $Root $relative) -PathType Leaf)) {
            $relative
        }
    }
}

function New-EngineInfo([string]$Root, [string]$Source) {
    return [pscustomobject]@{
        Root    = $Root
        Source  = $Source
        Version = (Get-EngineVersion $Root)
        Missing = @(Get-MissingEngineFiles $Root)
    }
}

function Find-UnrealEngine([string]$ExplicitPath) {
    # 1. Explicit -EnginePath: use it or fail loudly, never fall back silently.
    if ($ExplicitPath) {
        $root = Resolve-EngineRoot $ExplicitPath
        if (-not $root) {
            throw "-EnginePath '$ExplicitPath' does not exist."
        }
        $info = New-EngineInfo $root '-EnginePath'
        if ($info.Missing.Count -gt 0) {
            throw "-EnginePath '$root' is not a usable Unreal Engine install. Missing: $($info.Missing -join ', ')"
        }
        if (-not $info.Version) {
            throw "Could not determine the engine version of '$root' (no Engine\Build\Build.version and the folder is not named UE_5.x)."
        }
        if ($info.Version.Major -ne 5) {
            throw "-EnginePath '$root' is Unreal Engine $($info.Version.Major).$($info.Version.Minor); DEADFALL needs Unreal Engine 5.x."
        }
        return $info
    }

    $found = New-Object System.Collections.ArrayList

    # 2. Common install roots (UE_5.9 down to UE_5.4, or any UE_5.*).
    foreach ($installRoot in $InstallRoots) {
        if (Test-Path -LiteralPath $installRoot -PathType Container) {
            $dirs = @(Get-ChildItem -LiteralPath $installRoot -Directory -Filter 'UE_5.*' -ErrorAction SilentlyContinue)
            foreach ($dir in $dirs) {
                [void]$found.Add([pscustomobject]@{ Path = $dir.FullName; Source = $installRoot })
            }
        }
    }

    # 3. Windows Registry (written by the Epic Games Launcher).
    foreach ($pattern in $RegistryPatterns) {
        $entries = @(Get-ItemProperty -Path $pattern -ErrorAction SilentlyContinue)
        foreach ($entry in $entries) {
            if ($null -eq $entry) { continue }
            $property = $entry.PSObject.Properties['InstalledDirectory']
            if ($property -and $property.Value) {
                [void]$found.Add([pscustomobject]@{ Path = [string]$property.Value; Source = 'registry' })
            }
        }
    }

    $seen = @{}
    $usable = @()
    foreach ($item in $found) {
        $root = Resolve-EngineRoot $item.Path
        if (-not $root) { continue }
        if ($seen.ContainsKey($root)) { continue }
        $seen[$root] = $true

        $info = New-EngineInfo $root $item.Source
        if (-not $info.Version) { continue }
        if ($info.Version.Major -ne 5) { continue }
        if ($info.Missing.Count -gt 0) {
            Write-Warn "Ignoring incomplete engine install: $root (missing $($info.Missing -join ', '))"
            continue
        }
        $usable += $info
    }

    if ($usable.Count -eq 0) { return $null }
    return ($usable | Sort-Object -Property Version -Descending | Select-Object -First 1)
}

# ---------------------------------------------------------------------------
# .uproject patching (regex splice: keeps tabs, key order and UTF-8 text intact)
# ---------------------------------------------------------------------------
function Set-EngineAssociation([string]$UProjectPath, [string]$VersionLabel) {
    $text = [System.IO.File]::ReadAllText($UProjectPath)
    $match = [regex]::Match($text, '"EngineAssociation"\s*:\s*"([^"]*)"')
    if (-not $match.Success) {
        throw "Could not find an `"EngineAssociation`" entry in $UProjectPath."
    }

    $value = $match.Groups[1]
    if ($value.Value -eq $VersionLabel) {
        Write-Ok "EngineAssociation already `"$VersionLabel`""
        return
    }

    $patched = $text.Substring(0, $value.Index) + $VersionLabel + $text.Substring($value.Index + $value.Length)
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($UProjectPath, $patched, $utf8NoBom)
    Write-Ok "EngineAssociation patched: `"$($value.Value)`" -> `"$VersionLabel`""
}

function Test-VisualStudioCpp {
    $programFilesX86 = ${env:ProgramFiles(x86)}
    if (-not $programFilesX86) { return $false }
    $vswhere = Join-Path $programFilesX86 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) { return $false }
    $vsArgs = @('-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath')
    $installation = & $vswhere @vsArgs
    return [bool]$installation
}

# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
try {
    $total = [System.Diagnostics.Stopwatch]::StartNew()

    Write-Host ''
    Write-Host ('=' * 72) -ForegroundColor DarkRed
    Write-Host '  DEADFALL - Quarantine Sector 07   |   Unreal Engine 5 Edition' -ForegroundColor Red
    Write-Host '  1-click setup and launcher' -ForegroundColor DarkGray
    Write-Host ('=' * 72) -ForegroundColor DarkRed

    if ($env:OS -ne 'Windows_NT') {
        throw 'This launcher targets Windows. On other platforms open Deadfall.uproject with Unreal Engine 5 directly.'
    }
    if (-not (Test-Path -LiteralPath $ProjectPath -PathType Leaf)) {
        throw "Deadfall.uproject not found next to this script ($ProjectRoot)."
    }
    if ($SkipImport -and $ForceImport) {
        throw '-SkipImport and -ForceImport contradict each other. Pass only one of them.'
    }

    # ---- Engine ----------------------------------------------------------
    Write-Host ''
    Write-Host ' Locating Unreal Engine 5.x ...' -ForegroundColor Cyan
    $engine = Find-UnrealEngine $EnginePath
    if (-not $engine) {
        Write-Fail 'No usable Unreal Engine 5.x installation was found.'
        Write-Host ''
        Write-Host '  Searched:' -ForegroundColor Yellow
        foreach ($installRoot in $InstallRoots) { Write-Host "    $installRoot\UE_5.*" -ForegroundColor Yellow }
        foreach ($pattern in $RegistryPatterns) { Write-Host "    $pattern" -ForegroundColor Yellow }
        Write-Host ''
        Write-Host '  Install Unreal Engine 5.4 - 5.9 from the Epic Games Launcher, or point at it:' -ForegroundColor Yellow
        Write-Host '    .\setup_and_launch.ps1 -EnginePath "D:\Path\To\UE_5.6"' -ForegroundColor Yellow
        throw 'Unreal Engine 5.x not found.'
    }

    $versionLabel = "$($engine.Version.Major).$($engine.Version.Minor)"
    $BuildBat  = Join-Path $engine.Root 'Engine\Build\BatchFiles\Build.bat'
    $EditorCmd = Join-Path $engine.Root 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
    $EditorExe = Join-Path $engine.Root 'Engine\Binaries\Win64\UnrealEditor.exe'

    Write-Ok "Unreal Engine $($engine.Version) at $($engine.Root)  (via $($engine.Source))"
    if ($engine.Version.Minor -lt $MinSupportedMinor) {
        Write-Warn "DEADFALL is built for UE 5.$MinSupportedMinor or newer; $versionLabel may fail to compile or import."
    }
    Set-EngineAssociation $ProjectPath $versionLabel

    # ---- [1/3] Compile ---------------------------------------------------
    Write-Step '1' 'Compile C++ module  (DeadfallEditor | Win64 | Development)'
    if ($SkipBuild) {
        Write-Skip '-SkipBuild passed.'
        if (-not (Test-Path -LiteralPath $ModuleDll -PathType Leaf)) {
            Write-Warn 'Binaries\Win64\UnrealEditor-Deadfall.dll does not exist yet; the editor cannot load the game module until you build once.'
        }
    } else {
        if (-not (Test-VisualStudioCpp)) {
            Write-Warn 'No Visual Studio C++ toolchain detected. Trying the build anyway ...'
        }

        $stepTimer = [System.Diagnostics.Stopwatch]::StartNew()
        $buildArgs = @('DeadfallEditor', 'Win64', 'Development', "-Project=$ProjectPath", '-WaitMutex', '-FromMsBuild')
        Write-Info "Build.bat $($buildArgs -join ' ')"
        Write-Host ''

        & $BuildBat @buildArgs
        $buildExit = $LASTEXITCODE

        Write-Host ''
        if ($buildExit -ne 0) {
            Write-Fail "Build.bat exited with code $buildExit."
            Write-BuildHint
            throw 'C++ compilation failed.'
        }
        Write-Ok "DeadfallEditor compiled in $(Format-Elapsed $stepTimer)."
    }

    # ---- [2/3] Import assets + assemble map ------------------------------
    Write-Step '2' 'Import assets + assemble Sector 07  (Scripts\setup_deadfall.py)'
    $mapExists = Test-Path -LiteralPath $MapPath -PathType Leaf
    if ($SkipImport) {
        Write-Skip '-SkipImport passed.'
        if (-not $mapExists) {
            Write-Warn 'Sector07_Main.umap does not exist yet; the editor will open without the DEADFALL map.'
        }
    } elseif ($mapExists -and (-not $ForceImport)) {
        Write-Skip 'Sector07_Main.umap already exists (fast relaunch). Pass -ForceImport to rebuild it.'
    } else {
        if (-not (Test-Path -LiteralPath $ScriptPath -PathType Leaf)) {
            throw "Import script not found: $ScriptPath"
        }
        if (-not (Test-Path -LiteralPath $RawAssets -PathType Container)) {
            throw "RawAssets folder not found: $RawAssets"
        }
        if ($mapExists) {
            Write-Info '-ForceImport passed: re-running the import over the existing content.'
        }
        Write-Info 'A real GPU device is used (no -NullRHI) so materials and the SkyLight compile properly.'
        Write-Info 'The first run compiles shaders and can take several minutes.'

        $stepTimer = [System.Diagnostics.Stopwatch]::StartNew()
        $importArgs = @($ProjectPath, "-ExecutePythonScript=$ScriptPath", '-unattended', '-nop4', '-nosplash', '-FullStdOutLogOutput')
        Write-Info "UnrealEditor-Cmd.exe $($importArgs -join ' ')"
        Write-Host ''

        & $EditorCmd @importArgs
        $importExit = $LASTEXITCODE

        Write-Host ''
        if ($importExit -ne 0) {
            Write-Fail "UnrealEditor-Cmd.exe exited with code $importExit."
            Write-Info "Full log: $ImportLog"
            Write-Info 'Search the log for "Error" and for lines printed by setup_deadfall.py.'
            Write-Info 'Content written so far may be incomplete; re-run with -ForceImport after fixing the cause.'
            throw 'Asset import / map assembly failed.'
        }
        if (-not (Test-Path -LiteralPath $MapPath -PathType Leaf)) {
            Write-Fail 'The import finished with exit code 0 but Content\Deadfall\Maps\Sector07_Main.umap was not created.'
            Write-Info "Full log: $ImportLog"
            throw 'Sector07_Main.umap is missing after import.'
        }
        Write-Ok "Sector07_Main.umap built in $(Format-Elapsed $stepTimer)."
    }

    # ---- [3/3] Launch ----------------------------------------------------
    Write-Step '3' 'Launch Unreal Editor  (Sector07_Main)'
    if ($NoLaunch) {
        Write-Skip '-NoLaunch passed. Launch later with:  .\setup_and_launch.ps1 -SkipBuild'
    } else {
        # Single pre-quoted string: identical command line on PowerShell 5.1 and 7.
        $launchArgs = "`"$ProjectPath`" `"$MapAsset`""
        Start-Process -FilePath $EditorExe -ArgumentList $launchArgs -WorkingDirectory $ProjectRoot
        Write-Ok 'Unreal Editor is starting.'
        Write-Host ''
        Write-Host '  >>> Press Alt+P in the editor to Play. Hold the line, Sector 07. <<<' -ForegroundColor Magenta
    }

    Write-Host ''
    Write-Host " Done in $(Format-Elapsed $total)." -ForegroundColor Green
    Write-Host ''
    exit 0
}
catch {
    Write-Host ''
    Write-Host " ERROR: $($_.Exception.Message)" -ForegroundColor Red
    Write-Host ''
    exit 1
}
