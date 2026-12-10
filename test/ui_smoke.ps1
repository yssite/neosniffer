# Portable GUI smoke & visual regression verification script for NeoSniffer.
# Runs an isolated copy of out\NeoSniffer.exe against a synthetic temp folder;
# never modifies user files or the repository's local NeoSnifferConfig.xml.
param(
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) 'neosniffer-ui-smoke'),
    [switch]$Lifecycle,
    [switch]$FileOpen,
    [switch]$LiveDeleteOnly,
    [switch]$LiveDirect2D
)

$ErrorActionPreference = 'Stop'
$env:LIB = ''

$repoRoot = Split-Path -Parent $PSScriptRoot
$srcExe   = Join-Path $repoRoot 'out\NeoSniffer.exe'
if (!(Test-Path $srcExe)) {
    throw "Missing $srcExe. Build first with: powershell -ExecutionPolicy Bypass -File build.ps1 -Test"
}

$runDir = Join-Path $OutDir 'run'
$shots  = Join-Path $OutDir 'shots'
$sample = Join-Path $OutDir 'sample_tree'
New-Item -ItemType Directory -Force -Path $runDir, $shots, $sample | Out-Null

if (!(Test-Path (Join-Path $sample 'Media'))) {
    $spec = @(
        @{ Path='Media\Movies\Action_Film_4K.mkv'; Size=4200000 },
        @{ Path='Media\Movies\Documentary_HDR.mp4'; Size=2800000 },
        @{ Path='Media\Music\Symphony_No9.flac'; Size=1100000 },
        @{ Path='Media\Music\Podcast_Ep42.mp3'; Size=650000 },
        @{ Path='Media\Photos\Vacation_RAW_001.png'; Size=820000 },
        @{ Path='Media\Photos\Panorama_City.jpg'; Size=540000 },
        @{ Path='Builds\Release\NeoSniffer.exe'; Size=1850000 },
        @{ Path='Builds\Release\EngineCore.dll'; Size=1250000 },
        @{ Path='Builds\Archives\Backup_2026_11.7z'; Size=2400000 },
        @{ Path='Builds\Archives\SDK_Package.zip'; Size=1650000 },
        @{ Path='Logs\AppTrace\2026-11-26.log'; Size=920000 },
        @{ Path='Logs\AppTrace\CrashDump.bin'; Size=760000 },
        @{ Path='Docs\Architecture\DesignSpec.pdf'; Size=480000 },
        @{ Path='Docs\Notes\readme.txt'; Size=120000 }
    )
    foreach ($item in $spec) {
        $full = Join-Path $sample $item.Path
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($full)) | Out-Null
        $fs = [IO.File]::Create($full)
        $fs.SetLength($item.Size)
        $fs.Dispose()
    }
}

$exe = Join-Path $runDir 'NeoSniffer.exe'
$cfg = Join-Path $runDir 'NeoSnifferConfig.xml'
Copy-Item $srcExe $exe -Force
$srcMcp = Join-Path $repoRoot 'out\NeoSniffer.Mcp.exe'
if (Test-Path $srcMcp) { Copy-Item $srcMcp (Join-Path $runDir 'NeoSniffer.Mcp.exe') -Force }

Add-Type -IgnoreWarnings @'
using System;
using System.Runtime.InteropServices;
public static class NeoUiSmoke {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr child, string cls, string title);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr hwnd, uint cmd);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr dlg, int id);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wp, string lp);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr process, uint flags);
    [DllImport("user32.dll", SetLastError=true)] public static extern IntPtr SendMessageTimeout(
        IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp, uint flags, uint ms, out UIntPtr result);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out Rect r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hwnd, ref Point p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);
    [DllImport("user32.dll", EntryPoint="SendMessageW")]
    public static extern IntPtr ReadEditSelection(IntPtr hwnd, uint msg, out uint start, out uint end);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern bool MoveFile(string oldPath, string newPath);
    public struct Rect { public int Left, Top, Right, Bottom; }
    public struct Point { public int X, Y; }
}
'@
[NeoUiSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
Add-Type -AssemblyName System.Drawing

function Capture($hwnd, $name, [switch]$UsePrintWindow) {
    $r = New-Object NeoUiSmoke+Rect
    if (![NeoUiSmoke]::GetWindowRect($hwnd, [ref]$r)) { return }
    $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
    if ($w -le 0 -or $h -le 0) { return }
    $bmp = New-Object Drawing.Bitmap $w, $h
    $gfx = [Drawing.Graphics]::FromImage($bmp)
    try {
        if ($UsePrintWindow) {
            $hdc = $gfx.GetHdc()
            try { [NeoUiSmoke]::PrintWindow($hwnd, $hdc, 2) | Out-Null }
            finally { $gfx.ReleaseHdc($hdc) }
        } else {
            $gfx.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
        }
        $bmp.Save((Join-Path $shots $name), [Drawing.Imaging.ImageFormat]::Png)
    } finally { $gfx.Dispose(); $bmp.Dispose() }
}
function Pt($hwnd, $x96, $y96) {
    $dpi = [NeoUiSmoke]::GetDpiForWindow($hwnd); if ($dpi -le 0) { $dpi = 96 }
    return [IntPtr](([int]([math]::Round($y96*$dpi/96.0)) -shl 16) -bor ([int]([math]::Round($x96*$dpi/96.0)) -band 0xFFFF))
}
function Click96($hwnd, $x96, $y96) {
    $p = Pt $hwnd $x96 $y96
    [NeoUiSmoke]::PostMessage($hwnd, 0x200, [IntPtr]::Zero, $p) | Out-Null
    [NeoUiSmoke]::PostMessage($hwnd, 0x201, [IntPtr]1, $p) | Out-Null
    [NeoUiSmoke]::PostMessage($hwnd, 0x202, [IntPtr]::Zero, $p) | Out-Null
}
function Hover96($hwnd, $x96, $y96) {
    $dpi = [NeoUiSmoke]::GetDpiForWindow($hwnd)
    $p = New-Object NeoUiSmoke+Point
    $p.X = [int]($x96*$dpi/96); $p.Y = [int]($y96*$dpi/96)
    [NeoUiSmoke]::ClientToScreen($hwnd, [ref]$p) | Out-Null
    if (![NeoUiSmoke]::SetCursorPos($p.X, $p.Y)) { throw 'Could not move the cursor to the test window' }
}
function WaitHwnd($check, $ms = 6000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $ms) {
        $v = & $check
        if ($v -is [IntPtr] -and $v -ne [IntPtr]::Zero) { return $v }
        Start-Sleep -Milliseconds 60
    }
    return [IntPtr]::Zero
}
function WriteCfg($dark, $lang, $d2d, $prop = 0) {
    $dStr = if ($dark) { 'true' } else { 'false' }
    $d2dStr = if ($d2d) { 'true' } else { 'false' }
    @"
<?xml version="1.0" encoding="utf-8"?>
<SpaceSnifferConfig>
  <useMftScanner>false</useMftScanner>
  <darkMode>$dStr</darkMode>
  <followSystemTheme>false</followSystemTheme>
  <language>$lang</language>
  <treemapDirect2D>$d2dStr</treemapDirect2D>
  <proportions>$prop</proportions>
  <hideAdminHint>false</hideAdminHint>
</SpaceSnifferConfig>
"@ | Set-Content -Encoding UTF8 $cfg
}
function StopApp($p) {
    if ($p -and !$p.HasExited) {
        $p.CloseMainWindow() | Out-Null
        if (!$p.WaitForExit(2000)) { $p.Kill() }
    }
}

if ($LiveDeleteOnly) {
    $helper = Join-Path $runDir 'live_delete_fixture.exe'
    & x86_64-w64-mingw32-clang++ -std=c++20 -municode -static -Wall -Wextra (Join-Path $PSScriptRoot 'live_delete_fixture.cpp') -o $helper -lole32 -lshell32 -luuid
    if ($LASTEXITCODE) { throw 'Could not build the Shell operation fixture' }
    $fixturePath = Join-Path $OutDir ('live-fixture-' + [guid]::NewGuid().ToString('N'))
    foreach ($item in @{'Batch\first.txt'=2; 'Batch\second.txt'=2; 'locked.txt'=4; 'external.txt'=8; 'data.bin'=16}.GetEnumerator()) {
        $file = Join-Path $fixturePath $item.Key
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file)) | Out-Null
        $stream = [IO.File]::Create($file)
        try { $stream.SetLength($item.Value * 1MB) } finally { $stream.Dispose() }
    }

    WriteCfg $true 'en' $LiveDirect2D.IsPresent
    $p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}" filter "*.txt"' -f $fixturePath) -PassThru
    $explorer = $null
    try {
        $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
        $view = WaitHwnd { [NeoUiSmoke]::FindWindowEx($main, [IntPtr]::Zero, 'NeoSnifferViewWindow', [NullString]::Value) }
        $canvas = WaitHwnd {
            $c = [NeoUiSmoke]::FindWindowEx($view, [IntPtr]::Zero, 'NeoSnifferTreemapCanvas', [NullString]::Value)
            if ([NeoUiSmoke]::IsWindowVisible($c)) { $c }
        }
        if ($canvas -eq [IntPtr]::Zero) { throw 'Live fixture did not finish scanning' }
        $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
        [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1080*$dpi/96), [int](650*$dpi/96), 0x0040) | Out-Null
        Start-Sleep -Milliseconds 300
        Capture $main 'live-1-before.png' -UsePrintWindow
        & $helper partial $fixturePath
        if ($LASTEXITCODE) { throw 'Shell batch did not cancel after one successful deletion' }
        Start-Sleep -Milliseconds 850
        Capture $main 'live-2-partial.png' -UsePrintWindow

        & $helper locked $fixturePath
        if ($LASTEXITCODE) { throw 'The locked file did not survive the deletion attempt' }
        Start-Sleep -Milliseconds 850
        Capture $main 'live-3-failed.png' -UsePrintWindow

        # Prefer the document of a new, uniquely named Explorer window.
        $shell = New-Object -ComObject Shell.Application
        $existingWindows = @($shell.Windows() | ForEach-Object { $_.HWND })
        Start-Process explorer.exe -ArgumentList ('/n,"{0}"' -f $fixturePath)
        $windowWait = [Diagnostics.Stopwatch]::StartNew()
        do {
            foreach ($window in $shell.Windows()) {
                try {
                    if ($window.HWND -notin $existingWindows -and $window.Document.Folder.Self.Path -eq $fixturePath) {
                        $explorer = $window
                        break
                    }
                } catch { }
            }
            if (!$explorer) { Start-Sleep -Milliseconds 100 }
        } while (!$explorer -and $windowWait.ElapsedMilliseconds -lt 2500)
        $folder = if ($explorer) { $explorer.Document.Folder } else { $shell.NameSpace($fixturePath) }
        Write-Host $(if ($explorer) { 'External deletion via the fixture Explorer window' } else { 'External deletion via the Explorer Shell namespace' })
        $entry = $folder.ParseName('external.txt')
        if (!$entry) { throw 'External Shell test item is missing' }
        $entry.InvokeVerb('delete')
        $watch = [Diagnostics.Stopwatch]::StartNew()
        while ((Test-Path -LiteralPath (Join-Path $fixturePath 'external.txt')) -and $watch.ElapsedMilliseconds -lt 5000) {
            Start-Sleep -Milliseconds 100
        }
        if (Test-Path -LiteralPath (Join-Path $fixturePath 'external.txt')) {
            throw 'The Explorer Shell delete verb did not complete'
        }
        Start-Sleep -Milliseconds 850
        Capture $main 'live-4-external.png' -UsePrintWindow

        $oldName = Join-Path $fixturePath 'locked.txt'
        $renamed = Join-Path $fixturePath 'Locked.TXT'
        if (![NeoUiSmoke]::MoveFile($oldName, $renamed)) { throw 'Could not case-rename the fixture file' }
        Start-Sleep -Milliseconds 850
        Capture $main 'live-5-case-rename.png' -UsePrintWindow
        [IO.File]::Delete($renamed)
        Start-Sleep -Milliseconds 850
        Capture $main 'live-6-case-deleted.png' -UsePrintWindow
        [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1009, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 900
        Capture $main 'live-7-rescanned.png' -UsePrintWindow

        $hashes = @('before', 'partial', 'failed', 'external', 'case-rename', 'case-deleted', 'rescanned') | ForEach-Object -Begin { $i = 1 } -Process {
            (Get-FileHash -LiteralPath (Join-Path $shots "live-$i-$_.png")).Hash
            $i++
        }
        if ($hashes[0] -eq $hashes[1] -or $hashes[1] -ne $hashes[2] -or $hashes[2] -eq $hashes[3]) {
            throw 'The view did not change only after successful removals'
        }
        if ($hashes[3] -ne $hashes[4] -or $hashes[4] -eq $hashes[5] -or $hashes[5] -ne $hashes[6]) {
            throw 'Case-only rename followed by deletion did not agree with a full rescan'
        }
        Write-Host 'Live deletion smoke passed. Expected matched / scanned totals (MiB): 16 / 32, 14 / 30, 14 / 30, 6 / 22.'
    } finally {
        if ($explorer) { $explorer.Quit() }
        StopApp $p
    }
    return
}

# 1. Start Page & Settings tabs
WriteCfg $true 'zh' $true
$swStart = [Diagnostics.Stopwatch]::StartNew()
$p = Start-Process -FilePath $exe -PassThru
try {
    $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
    if ($main -eq [IntPtr]::Zero) { throw 'Main window did not appear' }
    $startupMs = $swStart.ElapsedMilliseconds
    $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    Start-Sleep -Milliseconds 300
    $p.Refresh()
    Write-Host ("StartPage: StartupMs={0}, DPI={1}, WorkingMB={2}" -f $startupMs, $dpi, [math]::Round($p.WorkingSet64/1MB,2))
    Capture $main '01_start_dark_zh.png' -UsePrintWindow

    $settings = [NeoUiSmoke]::GetDlgItem($main, 1004)
    if ($settings -eq [IntPtr]::Zero -or ![NeoUiSmoke]::IsWindowVisible($settings)) { throw 'Settings gear is missing' }
    Hover96 $main 350 (-14)
    Start-Sleep -Milliseconds 100
    Hover96 $settings 16 12
    [NeoUiSmoke]::PostMessage($settings, 0x0200, [IntPtr]::Zero, (Pt $settings 16 12)) | Out-Null
    $tip = WaitHwnd {
        $w = [NeoUiSmoke]::FindWindow('NeoSnifferToolbarTip', [NullString]::Value)
        if ($w -and [NeoUiSmoke]::IsWindowVisible($w)) { $w }
    } 2500
    if ($tip -eq [IntPtr]::Zero) { throw 'Toolbar hover tooltip did not appear' }
    Capture $tip '23_toolbar_settings_tooltip.png'
    [NeoUiSmoke]::PostMessage($settings, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $dlg = WaitHwnd {
        $h = [NeoUiSmoke]::FindWindow('NeoSnifferConfigDialogCompact', [NullString]::Value)
        if ($h -ne [IntPtr]::Zero -and [NeoUiSmoke]::GetWindow($h, 4) -eq $main) { $h } else { [IntPtr]::Zero }
    }
    if ($dlg -eq [IntPtr]::Zero) { throw 'Settings dialog did not appear' }
    [NeoUiSmoke]::SetWindowPos($dlg, [IntPtr](-1), 0, 0, 0, 0, 0x0013) | Out-Null
    Start-Sleep -Milliseconds 200
    if ([NeoUiSmoke]::IsWindowVisible($tip)) { throw 'Tooltip remained visible while Settings opened' }
    Capture $dlg '02_cfg_general.png' -UsePrintWindow
    Click96 $dlg 80 50; Start-Sleep -Milliseconds 150
    Capture $dlg '03_cfg_scanning.png' -UsePrintWindow
    Click96 $dlg 80 80; Start-Sleep -Milliseconds 150
    Capture $dlg '04_cfg_treemap.png' -UsePrintWindow
    Click96 $dlg 80 108; Start-Sleep -Milliseconds 150
    Capture $dlg '05_cfg_file_types.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($dlg, 0x0203, [IntPtr]1, (Pt $dlg 395 140)) | Out-Null
    $classEdit = WaitHwnd { [NeoUiSmoke]::FindWindowEx($dlg, [IntPtr]::Zero, 'Edit', [NullString]::Value) }
    if ($classEdit -eq [IntPtr]::Zero) { throw 'Double-click did not open the file-type editor' }
    Hover96 $classEdit 28 8
    [NeoUiSmoke]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
    try {
        Start-Sleep -Milliseconds 100
        Hover96 $classEdit 115 8
        Start-Sleep -Milliseconds 100
    } finally {
        [NeoUiSmoke]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
    }
    Start-Sleep -Milliseconds 120
    $selectionStart = [uint32]0
    $selectionEnd = [uint32]0
    $null = [NeoUiSmoke]::ReadEditSelection($classEdit, 0x00B0, [ref]$selectionStart, [ref]$selectionEnd)
    if ($selectionStart -ge $selectionEnd) { throw 'Dragging in the file-type cell did not select text' }
    Capture $dlg '26_file_type_text_selection.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($classEdit, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([NeoUiSmoke]::IsWindowVisible($classEdit)) { throw 'Escape did not cancel the file-type editor' }
    Click96 $dlg 80 136; Start-Sleep -Milliseconds 150
    Capture $dlg '06_cfg_about.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($dlg, 0x111, [IntPtr]2, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 150

    # F1 opens Quick Start, with dedicated tabs for filters, MCP, CLI, and output.
    [NeoUiSmoke]::PostMessage($main, 0x0100, [IntPtr]0x70, [IntPtr]::Zero) | Out-Null
    $help = WaitHwnd {
        $h = [NeoUiSmoke]::FindWindow('NeoSnifferHelpDialog', [NullString]::Value)
        if ($h -ne [IntPtr]::Zero -and [NeoUiSmoke]::GetWindow($h, 4) -eq $main) { $h } else { [IntPtr]::Zero }
    } 3000
    if ($help -eq [IntPtr]::Zero) { throw 'Help dialog did not appear' }
    [NeoUiSmoke]::SetWindowPos($help, [IntPtr](-1), 0, 0, 0, 0, 0x0013) | Out-Null
    Start-Sleep -Milliseconds 180
    Capture $help '15_help_quickstart_dark.png' -UsePrintWindow
    Click96 $help 80 55; Start-Sleep -Milliseconds 150
    Capture $help '19_help_filter_dark.png' -UsePrintWindow
    Click96 $help 80 85; Start-Sleep -Milliseconds 150
    Capture $help '20_help_mcp_dark.png' -UsePrintWindow
    Click96 $help 80 110; Start-Sleep -Milliseconds 150
    Capture $help '22_help_cli_dark.png' -UsePrintWindow
    Click96 $help 80 145; Start-Sleep -Milliseconds 150
    Capture $help '27_help_output_dark.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($help, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 120
} finally { StopApp $p }

# 1b. Light theme Start Page, general settings & Help MCP tab
WriteCfg $false 'zh' $true
$p = Start-Process -FilePath $exe -PassThru
try {
    $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
    if ($main -eq [IntPtr]::Zero) { throw 'Light start window did not appear' }
    $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    Start-Sleep -Milliseconds 250
    Capture $main '17_start_light_zh.png' -UsePrintWindow

    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1004, [IntPtr]::Zero) | Out-Null
    $dlg = WaitHwnd {
        $h = [NeoUiSmoke]::FindWindow('NeoSnifferConfigDialogCompact', [NullString]::Value)
        if ($h -ne [IntPtr]::Zero -and [NeoUiSmoke]::GetWindow($h, 4) -eq $main) { $h } else { [IntPtr]::Zero }
    }
    if ($dlg -ne [IntPtr]::Zero) {
        [NeoUiSmoke]::SetWindowPos($dlg, [IntPtr](-1), 0, 0, 0, 0, 0x0013) | Out-Null
        Capture $dlg '18_cfg_general_light.png' -UsePrintWindow
        [NeoUiSmoke]::PostMessage($dlg, 0x111, [IntPtr]2, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 120
    }

    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1020, [IntPtr]::Zero) | Out-Null
    $help = WaitHwnd {
        $h = [NeoUiSmoke]::FindWindow('NeoSnifferHelpDialog', [NullString]::Value)
        if ($h -ne [IntPtr]::Zero -and [NeoUiSmoke]::GetWindow($h, 4) -eq $main) { $h } else { [IntPtr]::Zero }
    } 3000
    if ($help -ne [IntPtr]::Zero) {
        [NeoUiSmoke]::SetWindowPos($help, [IntPtr](-1), 0, 0, 0, 0, 0x0013) | Out-Null
        Start-Sleep -Milliseconds 180
        Capture $help '21_help_mcp_light.png' -UsePrintWindow
        [NeoUiSmoke]::PostMessage($help, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    }
} finally { StopApp $p }

# 1c. Active Loading / Scanning State Panel (title + 60fps sharp progress bar + sharp Stop button)
$loadingDu = Join-Path $OutDir 'loading_state.du'
if (!(Test-Path $loadingDu)) {
    $w = New-Object IO.StreamWriter($loadingDu, $false, (New-Object Text.UTF8Encoding($false)))
    try {
        $w.WriteLine('<dir> 1005715456 X:\ScanState')
        foreach ($i in 1..450000) { $w.WriteLine("4096 X:\ScanState\file-$i.bin") }
    } finally { $w.Dispose() }
}
WriteCfg $true 'zh' $true
$p = Start-Process -FilePath $exe -ArgumentList ('load "{0}"' -f $loadingDu) -PassThru
try {
    $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
    $view = WaitHwnd { [NeoUiSmoke]::FindWindowEx($main, [IntPtr]::Zero, 'NeoSnifferViewWindow', [NullString]::Value) }
    if ($main -ne [IntPtr]::Zero -and $view -ne [IntPtr]::Zero) {
        $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
        [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
        Start-Sleep -Milliseconds 120
        Capture $main '16_scanning_state_dark.png' -UsePrintWindow
    }
} finally { StopApp $p }

# 2. Direct2D Treemap, Drill-down, Filter Enter, Empty Filter, Narrow Window, Light Theme
WriteCfg $true 'zh' $true
$p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}"' -f $sample) -PassThru
try {
    $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
    $view = WaitHwnd { [NeoUiSmoke]::FindWindowEx($main, [IntPtr]::Zero, 'NeoSnifferViewWindow', [NullString]::Value) }
    $canvas = WaitHwnd {
        $c = [NeoUiSmoke]::FindWindowEx($view, [IntPtr]::Zero, 'NeoSnifferTreemapCanvas', [NullString]::Value)
        if ($c -ne [IntPtr]::Zero -and [NeoUiSmoke]::IsWindowVisible($c)) { $c } else { [IntPtr]::Zero }
    }
    if ($canvas -eq [IntPtr]::Zero) { throw 'Direct2D treemap canvas did not appear' }
    $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    Start-Sleep -Milliseconds 350

    [NeoUiSmoke]::PostMessage($view, 0x200, [IntPtr]::Zero, (Pt $view 200 220)) | Out-Null
    Start-Sleep -Milliseconds 200
    Capture $main '07_treemap_dark_zh_d2d.png'

    [NeoUiSmoke]::PostMessage($view, 0x0203, [IntPtr]::Zero, (Pt $view 60 42)) | Out-Null
    Start-Sleep -Milliseconds 350
    [NeoUiSmoke]::PostMessage($view, 0x200, [IntPtr]::Zero, (Pt $view 120 120)) | Out-Null
    Start-Sleep -Milliseconds 150
    Capture $main '08_drilled_breadcrumb.png'

    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1008, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300

    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1028, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 200
    $edit = [NeoUiSmoke]::GetDlgItem($view, 1)
    if ($edit -eq [IntPtr]::Zero) { throw 'Filter edit control not found' }
    [NeoUiSmoke]::SendMessage($edit, 0x000C, [IntPtr]::Zero, '*.mkv') | Out-Null
    [NeoUiSmoke]::PostMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 250
    Capture $main '09_filter_mkv_enter.png'

    [NeoUiSmoke]::SendMessage($edit, 0x000C, [IntPtr]::Zero, '*.nonexistent_xyz') | Out-Null
    [NeoUiSmoke]::PostMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 250
    Capture $main '10_filter_empty_state.png'

    [NeoUiSmoke]::SendMessage($edit, 0x000C, [IntPtr]::Zero, '') | Out-Null
    [NeoUiSmoke]::PostMessage($edit, 0x0100, [IntPtr]0x0D, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 200
    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1028, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 200

    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](760*$dpi/96), [int](540*$dpi/96), 0x0040) | Out-Null
    Start-Sleep -Milliseconds 300
    Capture $main '11_narrow_compact_toolbar.png'
    [NeoUiSmoke]::PostMessage($main, 0x0104, [IntPtr]0x28, [IntPtr]0x20000001) | Out-Null
    $more = WaitHwnd {
        $w = [NeoUiSmoke]::FindWindow('NeoSnifferPopupMenu', [NullString]::Value)
        if ([NeoUiSmoke]::IsWindowVisible($w) -and [NeoUiSmoke]::GetWindow($w, 4) -eq $main) { $w }
    } 2000
    if ($more -eq [IntPtr]::Zero) { throw 'Narrow toolbar More menu did not open' }
    Capture $more '24_toolbar_more.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($main, 0x0100, [IntPtr]0x26, [IntPtr]::Zero) | Out-Null  # Up selects the last entry, Help
    [NeoUiSmoke]::PostMessage($main, 0x0100, [IntPtr]0x0D, [IntPtr]::Zero) | Out-Null
    $help = WaitHwnd { [NeoUiSmoke]::FindWindow('NeoSnifferHelpDialog', [NullString]::Value) } 2000
    if ($help -eq [IntPtr]::Zero) { throw 'Help was not reachable from More' }
    [NeoUiSmoke]::PostMessage($help, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 150

    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1004, [IntPtr]::Zero) | Out-Null
    $dlg = WaitHwnd { [NeoUiSmoke]::FindWindow('NeoSnifferConfigDialogCompact', [NullString]::Value) }
    if ($dlg -eq [IntPtr]::Zero) { throw 'Settings did not open for theme change' }
    Click96 $dlg 570 94
    [NeoUiSmoke]::PostMessage($dlg, 0x0100, [IntPtr]0x0D, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 250
    [NeoUiSmoke]::PostMessage($view, 0x200, [IntPtr]::Zero, (Pt $view 200 220)) | Out-Null
    Start-Sleep -Milliseconds 200
    Capture $main '12_treemap_light_zh_d2d.png'
} finally { StopApp $p }

# 3. Proportions = +30 (no overflow/clipping)
WriteCfg $true 'zh' $true 30
$p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}"' -f $sample) -PassThru
try {
    $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
    $view = WaitHwnd { [NeoUiSmoke]::FindWindowEx($main, [IntPtr]::Zero, 'NeoSnifferViewWindow', [NullString]::Value) }
    $canvas = WaitHwnd {
        $c = [NeoUiSmoke]::FindWindowEx($view, [IntPtr]::Zero, 'NeoSnifferTreemapCanvas', [NullString]::Value)
        if ($c -ne [IntPtr]::Zero -and [NeoUiSmoke]::IsWindowVisible($c)) { $c } else { [IntPtr]::Zero }
    }
    if ($canvas -eq [IntPtr]::Zero) { throw 'Proportions canvas did not appear' }
    $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    Start-Sleep -Milliseconds 300
    Capture $main '13_proportions_30.png'
} finally { StopApp $p }

# 4. English + GDI fallback
WriteCfg $true 'en' $false 0
$p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}"' -f $sample) -PassThru
try {
    $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
    $view = WaitHwnd { [NeoUiSmoke]::FindWindowEx($main, [IntPtr]::Zero, 'NeoSnifferViewWindow', [NullString]::Value) }
    $canvas = WaitHwnd {
        $c = [NeoUiSmoke]::FindWindowEx($view, [IntPtr]::Zero, 'NeoSnifferTreemapCanvas', [NullString]::Value)
        if ($c -ne [IntPtr]::Zero -and [NeoUiSmoke]::IsWindowVisible($c)) { $c } else { [IntPtr]::Zero }
    }
    if ($canvas -eq [IntPtr]::Zero) { throw 'GDI canvas did not appear' }
    $dpi = [NeoUiSmoke]::GetDpiForWindow($main)
    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    Start-Sleep -Milliseconds 300
    [NeoUiSmoke]::PostMessage($view, 0x200, [IntPtr]::Zero, (Pt $view 200 220)) | Out-Null
    Start-Sleep -Milliseconds 200
    Capture $main '14_treemap_dark_en_gdi.png'
} finally { StopApp $p }

if ($FileOpen) {
    # Exercise both choices with a script that only writes a marker beside itself.
    $openFixture = Join-Path $OutDir ('open-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $openFixture | Out-Null
    $marker = Join-Path $openFixture 'started.txt'
    @('@echo off', 'echo launched>"%~dp0started.txt"') |
        Set-Content -Encoding ASCII (Join-Path $openFixture 'sample.CMD')
    WriteCfg $true 'en' $true
    $p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}"' -f $openFixture) -PassThru
    try {
        $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
        $view = WaitHwnd { [NeoUiSmoke]::FindWindowEx($main, [IntPtr]::Zero, 'NeoSnifferViewWindow', [NullString]::Value) }
        $canvas = WaitHwnd {
            $c = [NeoUiSmoke]::FindWindowEx($view, [IntPtr]::Zero, 'NeoSnifferTreemapCanvas', [NullString]::Value)
            if ([NeoUiSmoke]::IsWindowVisible($c)) { $c }
        }
        if ($canvas -eq [IntPtr]::Zero) { throw 'Open-file scan did not render' }
        foreach ($choice in @(7, 6)) { # IDNO, IDYES
            [NeoUiSmoke]::PostMessage($view, 0x0203, [IntPtr]1, (Pt $view 140 155)) | Out-Null
            $confirm = WaitHwnd {
                $w = [NeoUiSmoke]::FindWindow('#32770', 'Confirm File Open')
                if ($w -and [NeoUiSmoke]::GetWindow($w, 4) -eq $main) { $w }
            }
            if ($confirm -eq [IntPtr]::Zero -or (Test-Path -LiteralPath $marker)) {
                throw 'Double-click did not ask before running the script'
            }
            $default = [NeoUiSmoke]::SendMessage($confirm, 0x0400, [IntPtr]::Zero, [NullString]::Value)
            if (($default.ToInt64() -band 0xFFFF) -ne 7) { throw 'Confirmation did not default to No' }
            Capture $confirm '25_file_open_confirm.png' -UsePrintWindow
            $button = [NeoUiSmoke]::GetDlgItem($confirm, $choice)
            [NeoUiSmoke]::PostMessage($button, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
            $sw = [Diagnostics.Stopwatch]::StartNew()
            while ([NeoUiSmoke]::IsWindowVisible($confirm) -and $sw.ElapsedMilliseconds -lt 2000) {
                Start-Sleep -Milliseconds 50
            }
            if ([NeoUiSmoke]::IsWindowVisible($confirm)) { throw 'Confirmation did not close' }
        }
        $sw.Restart()
        while (!(Test-Path -LiteralPath $marker) -and $sw.ElapsedMilliseconds -lt 3000) {
            Start-Sleep -Milliseconds 50
        }
        if (!(Test-Path -LiteralPath $marker)) { throw 'Confirmed script did not open' }
        Write-Host 'Open-file confirmation: No and Yes passed'
    } finally { StopApp $p }
}

if ($Lifecycle) {
    function Views($main) {
        $view = [IntPtr]::Zero
        while ($true) {
            $view = [NeoUiSmoke]::FindWindowEx($main, $view, 'NeoSnifferViewWindow', [NullString]::Value)
            if ($view -eq [IntPtr]::Zero) { break }
            $view
        }
    }
    function Canvas($view) {
        return [NeoUiSmoke]::FindWindowEx($view, [IntPtr]::Zero, 'NeoSnifferTreemapCanvas', [NullString]::Value)
    }
    function Command($main, $id) {
        [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]$id, [IntPtr]::Zero) | Out-Null
    }
    function Probe($main) {
        $result = [UIntPtr]::Zero
        if ([NeoUiSmoke]::SendMessageTimeout($main, 0, [IntPtr]::Zero, [IntPtr]::Zero, 0x2, 500, [ref]$result) -eq [IntPtr]::Zero) {
            throw 'Main window did not service a message in 500 ms'
        }
    }
    function SampleResources($process, $cycles, $backend) {
        $process.Refresh()
        [pscustomobject]@{
            Backend = $backend
            Cycles = $cycles
            PrivateMiB = [math]::Round($process.PrivateMemorySize64 / 1MB, 2)
            Handles = $process.HandleCount
            Gdi = [NeoUiSmoke]::GetGuiResources($process.Handle, 0)
            User = [NeoUiSmoke]::GetGuiResources($process.Handle, 1)
        }
    }
    $other = Join-Path $OutDir ('other_' + [char]0x6587)
    $deep = $other
    foreach ($i in 1..20) { $deep = Join-Path $deep "depth$i" }
    $null = New-Item -ItemType Directory -Path $deep, (Join-Path $other 'empty') -Force
    $deepFile = Join-Path $deep 'leaf.bin'
    [IO.File]::WriteAllBytes($deepFile, [byte[]](1,2,3))
    $fixture = Join-Path $OutDir 'large.du'
    $writer = New-Object IO.StreamWriter($fixture, $false, (New-Object Text.UTF8Encoding($false)))
    try {
        $writer.WriteLine('<dir> 1005715456 X:\Audit')
        $writer.WriteLine('268435456 X:\Audit\large.bin')
        foreach ($i in 1..180000) { $writer.WriteLine("4096 X:\Audit\file-$i.txt") }
    } finally { $writer.Dispose() }

    WriteCfg $true 'en' $true
    $p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}" scan "{1}" load "{2}"' -f $other,$sample,$fixture) -PassThru
    try {
        $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
        $visible = WaitHwnd {
            $views = @(Views $main)
            if ($views.Count -eq 3) { $views | Where-Object { [NeoUiSmoke]::IsWindowVisible($_) } }
        }
        if ($visible -eq [IntPtr]::Zero) { throw 'Three views did not open' }
        Probe $main
        [NeoUiSmoke]::PostMessage($main, 0x0208, [IntPtr]::Zero, (Pt $main 85 55)) | Out-Null
        if ((WaitHwnd { if (@(Views $main).Count -eq 2) { $main } }) -eq [IntPtr]::Zero -or
            ![NeoUiSmoke]::IsWindowVisible($visible)) { throw 'Closing a background tab changed the active view' }
        $canvas = WaitHwnd { $c = Canvas $visible; if ([NeoUiSmoke]::IsWindowVisible($c)) { $c } }
        if ($canvas -eq [IntPtr]::Zero) { throw 'Large snapshot did not finish' }
        Capture $main '15_large_snapshot.png'
        Command $main 1031
        $live = WaitHwnd {
            $views = @(Views $main)
            if ($views.Count -eq 1 -and [NeoUiSmoke]::IsWindowVisible((Canvas $views[0]))) { $views[0] }
        }
        if ($live -eq [IntPtr]::Zero) { throw 'Could not return to the live scan' }
        Command $main 1009
        Command $main 1027
        Command $main 1027
        Probe $main
        Start-Sleep -Milliseconds 220
        if ([NeoUiSmoke]::IsWindowVisible((Canvas $live))) { throw 'Cancelled scan published results' }
        Command $main 1009
        if ((WaitHwnd { $c = Canvas $live; if ([NeoUiSmoke]::IsWindowVisible($c)) { $c } }) -eq [IntPtr]::Zero) {
            throw 'Retry did not publish a fresh scan'
        }
        Command $main 1009
        Command $main 1031
        Probe $main
        if ((WaitHwnd { if (@(Views $main).Count -eq 0) { $main } }) -eq [IntPtr]::Zero) { throw 'Active scanning tab failed to close' }
    } finally { StopApp $p }

    $samples = foreach ($mode in @($true, $false)) {
        WriteCfg $false 'en' $mode
        $p = Start-Process -FilePath $exe -ArgumentList ('scan "{0}"' -f $sample) -PassThru
        try {
            $main = WaitHwnd { $p.Refresh(); $p.MainWindowHandle }
            $view = WaitHwnd { $v = Views $main; if ($v -and [NeoUiSmoke]::IsWindowVisible((Canvas $v))) { $v } }
            if ($view -eq [IntPtr]::Zero) { throw 'Treemap did not appear for navigation loop' }
            $backend = if ($mode) { 'Direct2D requested' } else { 'GDI forced' }
            foreach ($i in 1..60) {
                [NeoUiSmoke]::PostMessage($view, 0x0203, [IntPtr]::Zero, (Pt $view 60 42)) | Out-Null
                Start-Sleep -Milliseconds 70
                Command $main 1005
                Start-Sleep -Milliseconds 70
                if ($i % 15 -eq 0) { Probe $main; SampleResources $p $i $backend }
            }
        } finally { StopApp $p }
    }
    $samples | Export-Csv -NoTypeInformation (Join-Path $OutDir 'resources.csv')
    $samples | Format-Table -AutoSize
    Write-Host 'Lifecycle smoke passed (load, background close, Cancel, Retry, scanning close, rapid navigation).'
}

Write-Host "UI smoke passed. Screenshots written to: $shots"
Get-ChildItem $shots | Select-Object Name, Length | Format-Table -AutoSize
