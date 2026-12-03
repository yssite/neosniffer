# Portable GUI smoke & visual regression verification script for NeoSniffer.
# Runs an isolated copy of out\NeoSniffer.exe against a synthetic temp folder;
# never modifies user files or the repository's local NeoSnifferConfig.xml.
param(
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) 'neosniffer-ui-smoke'),
    [switch]$Lifecycle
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
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
    public struct Rect { public int Left, Top, Right, Bottom; }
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

    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1004, [IntPtr]::Zero) | Out-Null
    $dlg = WaitHwnd {
        $h = [NeoUiSmoke]::FindWindow('NeoSnifferConfigDialogCompact', [NullString]::Value)
        if ($h -ne [IntPtr]::Zero -and [NeoUiSmoke]::GetWindow($h, 4) -eq $main) { $h } else { [IntPtr]::Zero }
    }
    if ($dlg -eq [IntPtr]::Zero) { throw 'Settings dialog did not appear' }
    [NeoUiSmoke]::SetWindowPos($dlg, [IntPtr](-1), 0, 0, 0, 0, 0x0013) | Out-Null
    Start-Sleep -Milliseconds 200
    Capture $dlg '02_cfg_geometry.png' -UsePrintWindow
    Click96 $dlg 80 50; Start-Sleep -Milliseconds 150
    Capture $dlg '03_cfg_animation.png' -UsePrintWindow
    Click96 $dlg 80 80; Start-Sleep -Milliseconds 150
    Capture $dlg '04_cfg_behavior.png' -UsePrintWindow
    Click96 $dlg 80 108; Start-Sleep -Milliseconds 150
    Capture $dlg '05_cfg_appearance.png' -UsePrintWindow
    Click96 $dlg 80 136; Start-Sleep -Milliseconds 150
    Capture $dlg '06_cfg_classes.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($dlg, 0x111, [IntPtr]2, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 150

    # Unified Help Dialog tabs (Quick Start, Filter & Tags, MCP for AI, About)
    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1033, [IntPtr]::Zero) | Out-Null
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
    Click96 $help 80 145; Start-Sleep -Milliseconds 150
    Capture $help '22_help_about_dark.png' -UsePrintWindow
    [NeoUiSmoke]::PostMessage($help, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 120
} finally { StopApp $p }

# 1b. Light theme Start Page, Settings Appearance & Help MCP tab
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
        Click96 $dlg 80 108; Start-Sleep -Milliseconds 180
        Capture $dlg '18_cfg_appearance_light.png' -UsePrintWindow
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

    [NeoUiSmoke]::SetWindowPos($main, [IntPtr](-1), 40, 40, [int](1240*$dpi/96), [int](780*$dpi/96), 0x0040) | Out-Null
    [NeoUiSmoke]::PostMessage($main, 0x111, [IntPtr]1015, [IntPtr]::Zero) | Out-Null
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
