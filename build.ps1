param(
    [ValidateSet("x64", "arm64")]
    [string]$Target = "x64",
    [switch]$Test,
    [switch]$Symbols,
    [switch]$Package
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = Join-Path $root "src"
$testDir = Join-Path $root "test"
$outDir = if ($Target -eq "x64") { Join-Path $root "out" } else { Join-Path (Join-Path $root "out") $Target }
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

# Resolve toolchain for the selected target
if ($Target -eq "arm64") {
    $clang = (Get-Command aarch64-w64-mingw32-clang++ -ErrorAction SilentlyContinue).Source
    if (-not $clang) {
        Write-Host "ERROR: ARM64 cross-compiler 'aarch64-w64-mingw32-clang++' was not found in PATH." -ForegroundColor Red
        Write-Host "Install an llvm-mingw 20.x release with aarch64 support (https://github.com/mstorsjo/llvm-mingw/releases) or build with -Target x64." -ForegroundColor Yellow
        exit 1
    }
    $windres = (Get-Command aarch64-w64-mingw32-windres -ErrorAction SilentlyContinue).Source
    $windresTarget = "aarch64-w64-mingw32"
} else {
    $clang = (Get-Command x86_64-w64-mingw32-clang++ -ErrorAction SilentlyContinue).Source
    if (-not $clang) { $clang = (Get-Command clang++ -ErrorAction SilentlyContinue).Source }
    if (-not $clang) {
        Write-Host "ERROR: 'clang++' (llvm-mingw 20.x) was not found in PATH." -ForegroundColor Red
        Write-Host "Install llvm-mingw from https://github.com/mstorsjo/llvm-mingw/releases and add its bin/ directory to PATH." -ForegroundColor Yellow
        exit 1
    }
    $windres = (Get-Command x86_64-w64-mingw32-windres -ErrorAction SilentlyContinue).Source
    if (-not $windres) { $windres = (Get-Command llvm-windres -ErrorAction SilentlyContinue).Source }
    if (-not $windres) { $windres = (Get-Command windres -ErrorAction SilentlyContinue).Source }
    $windresTarget = "x86_64-w64-mingw32"
}

$common = @(
    "-std=c++20", "-municode", "-static",
    "-ffunction-sections", "-fdata-sections", "-fmerge-all-constants",
    "-fno-rtti", "-fno-exceptions",
    "-finput-charset=UTF-8", "-fexec-charset=UTF-8",
    "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-missing-field-initializers",
    "-DUNICODE", "-D_UNICODE", "-DNOMINMAX", "-DWIN32_LEAN_AND_MEAN"
)
if (-not $Symbols) {
    $common += "-flto=thin"
} else {
    $common += "-g"
}

$linkFlags = @(
    "-Wl,--gc-sections",
    "-Wl,--icf=all"
)
if (-not $Symbols) {
    $linkFlags += "-Wl,--strip-all"
}

$guiLibs = @(
    "-lgdi32", "-luser32", "-lcomctl32", "-ldwmapi", "-lshell32", "-lole32",
    "-luxtheme", "-ladvapi32", "-lmsimg32", "-lcomdlg32",
    "-luuid", "-ld2d1", "-ldwrite", "-lwinhttp"
)

$consoleLibs = @(
    "-ladvapi32"
)

function Build-Binary {
    param(
        [string]$Name,
        [string]$Subsystem,
        [string[]]$Sources,
        [string[]]$Libs,
        [string[]]$ExtraFlags = @(),
        [string[]]$ExtraObjs = @()
    )

    $objDir = Join-Path $outDir "obj_$Name"
    New-Item -ItemType Directory -Force -Path $objDir | Out-Null
    $objs = @()
    $i = 0
    $hotNames = @("core_scan", "core_tree", "core_filter", "core_export", "core_snapshot", "ui_treemap", "ui_treemap_layout", "ui_types")
    foreach ($s in $Sources) {
        if (-not (Test-Path $s)) { throw "missing source file: $s" }
        $baseName = [IO.Path]::GetFileNameWithoutExtension($s)
        # The infrequently opened dialogs account for a sizable part of the single-file GUI.
        $optFlag = if ($hotNames -contains $baseName) { "-O2" }
                   elseif ($baseName -in "ui_help", "ui_config") { "-Oz" }
                   else { "-Os" }
        $obj = Join-Path $objDir ("{0:D3}_{1}.o" -f $i, $baseName)
        $i++
        & $clang @common $optFlag @ExtraFlags -I $srcDir -c $s -o $obj
        if ($LASTEXITCODE -ne 0) { throw "compile failed: $s" }
        $objs += $obj
    }
    $objs += $ExtraObjs
    $exe = Join-Path $outDir "$Name.exe"
    if (Test-Path $exe) { Remove-Item -LiteralPath $exe -Force }
    & $clang @common "-Wl,--subsystem,$Subsystem" @linkFlags -o $exe @objs @Libs
    if ($LASTEXITCODE -ne 0) { throw "link failed: $Name" }
    $len = (Get-Item $exe).Length
    Write-Host ("  built {0}  ({1:N0} bytes)" -f $exe, $len)
    return $exe
}

$coreSources = @(
    (Join-Path $srcDir "core_scan.cpp"),
    (Join-Path $srcDir "core_tree.cpp"),
    (Join-Path $srcDir "core_filter.cpp"),
    (Join-Path $srcDir "core_config.cpp"),
    (Join-Path $srcDir "core_export.cpp"),
    (Join-Path $srcDir "core_output.cpp")
)

$snapshotSources = @(
    (Join-Path $srcDir "core_snapshot.cpp"),
    (Join-Path $srcDir "snapshot_codec.cpp")
)

$guiSources = $coreSources + $snapshotSources + @(
    (Join-Path $srcDir "main.cpp"),
    (Join-Path $srcDir "app_cli.cpp"),
    (Join-Path $srcDir "core_report.cpp"),
    (Join-Path $srcDir "ui_treemap.cpp"),
    (Join-Path $srcDir "ui_treemap_layout.cpp"),
    (Join-Path $srcDir "ui_live.cpp"),
    (Join-Path $srcDir "ui_view.cpp"),
    (Join-Path $srcDir "ui_types.cpp"),
    (Join-Path $srcDir "ui_legend.cpp"),
    (Join-Path $srcDir "ui_drives.cpp"),
    (Join-Path $srcDir "ui_config.cpp"),
    (Join-Path $srcDir "ui_help.cpp"),
    (Join-Path $srcDir "ui_commands.cpp"),
    (Join-Path $srcDir "ui_shell.cpp"),
    (Join-Path $srcDir "i18n.cpp")
)

$mcpSources = $coreSources + @(
    (Join-Path $srcDir "mcp_main.cpp")
)

Write-Host "Building NeoSniffer ($Target)..."
$resObjs = @()
$rcFile = Join-Path $root "app.rc"
$icoFile = Join-Path $srcDir "app.ico"
if ((Test-Path $rcFile) -and (Test-Path $icoFile)) {
    $rcObjDir = Join-Path $outDir "obj_NeoSniffer"
    New-Item -ItemType Directory -Force -Path $rcObjDir | Out-Null
    $llvmRc = (Get-Command llvm-rc -ErrorAction SilentlyContinue).Source
    if ($windres) {
        $resObj = Join-Path $rcObjDir "app.res.o"
        & $windres -I $root -i $rcFile -O coff -o $resObj
        if ($LASTEXITCODE -ne 0) { throw "windres failed: $rcFile" }
        $resObjs += $resObj
    } elseif ($llvmRc) {
        $ppRc = Join-Path $rcObjDir "app.pp.rc"
        & $clang -E -x c -P -DRC_INVOKED -I $root $rcFile -o $ppRc
        if ($LASTEXITCODE -ne 0) { throw "rc preprocess failed: $rcFile" }
        $resFile = Join-Path $rcObjDir "app.res"
        & $llvmRc /I $root /FO $resFile $ppRc
        if ($LASTEXITCODE -ne 0) { throw "llvm-rc failed: $rcFile" }
        $resObjs += $resFile
    } else {
        Write-Warning "Neither windres ($windresTarget) nor llvm-rc found in PATH; skipping app.rc embedding."
    }
} elseif (Test-Path $rcFile) {
    Write-Warning "src/app.ico not found; skipping app.rc resource embedding."
}

$null = Build-Binary -Name "NeoSniffer" -Subsystem "windows" -Sources $guiSources -Libs $guiLibs -ExtraObjs $resObjs
$null = Build-Binary -Name "NeoSniffer.Mcp" -Subsystem "console" -Sources $mcpSources -Libs $consoleLibs

if ($Test) {
    $mftTestSrc = Join-Path $testDir "mfttest.cpp"
    if (-not (Test-Path $mftTestSrc)) { throw "missing test file: $mftTestSrc" }
    Write-Host "Building unit tests ($Target)..."
    $testSources = $coreSources + $snapshotSources + @(
        (Join-Path $srcDir "ui_treemap_layout.cpp"),
        (Join-Path $srcDir "ui_types.cpp"),
        (Join-Path $srcDir "ui_legend.cpp"),
        (Join-Path $srcDir "i18n.cpp"),
        $mftTestSrc
    )
    $testExe = Build-Binary -Name "mfttest" -Subsystem "console" -Sources $testSources -Libs ($consoleLibs + "-luser32" + "-lgdi32") -ExtraFlags @("-DSS_TEST_HOOKS")
    if ($Target -eq "x64" -or $env:PROCESSOR_ARCHITECTURE -eq "ARM64") {
        Write-Host "Running mfttest..."
        & $testExe
        if ($LASTEXITCODE -ne 0) {
            Write-Host "Unit tests FAILED (exit code $LASTEXITCODE)." -ForegroundColor Red
            exit $LASTEXITCODE
        }
    } else {
        Write-Host "Skipping execution of $Target test binary on $($env:PROCESSOR_ARCHITECTURE) host."
    }
}

if ($Package) {
    $versionHeader = Get-Content -Raw (Join-Path $srcDir "app_version.h")
    $parts = foreach ($component in "MAJOR", "MINOR", "PATCH") {
        if ($versionHeader -notmatch "(?m)^#define NEOSNIFFER_VERSION_$component\s+(\d+)\s*$") {
            throw "Missing $component version in app_version.h"
        }
        $Matches[1]
    }
    $ver = $parts -join "."
    $zipPath = Join-Path $outDir ("NeoSniffer-{0}-win-{1}.zip" -f $ver, $Target)
    if (Test-Path $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
    $pkgItems = @(
        (Join-Path $outDir "NeoSniffer.exe"),
        (Join-Path $outDir "NeoSniffer.Mcp.exe"),
        (Join-Path $root "LICENSE"),
        (Join-Path $root "README.md"),
        (Join-Path $root "README_CN.md")
    ) | Where-Object { Test-Path $_ }
    Compress-Archive -Path $pkgItems -DestinationPath $zipPath -CompressionLevel Optimal
    $zipLen = (Get-Item $zipPath).Length
    Write-Host ("  packaged {0}  ({1:N0} bytes)" -f $zipPath, $zipLen)
}

Write-Host "Done. Output: $outDir"
