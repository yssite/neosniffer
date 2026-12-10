param(
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('neosniffer-cli-' + [Guid]::NewGuid().ToString('N')))
)

$ErrorActionPreference = 'Stop'
$source = Join-Path (Split-Path -Parent $PSScriptRoot) 'out\NeoSniffer.exe'
$inputDir = Join-Path $OutDir 'input fixture'
New-Item -ItemType Directory -Force -Path $inputDir | Out-Null
$exe = Join-Path $OutDir 'NeoSniffer.exe'
Copy-Item $source $exe
Set-Content -LiteralPath (Join-Path $inputDir ('keep-' + [char]0x4E2D + '.txt')) -Value 'keep'
Set-Content -LiteralPath (Join-Path $inputDir 'omit.log') -Value 'omit'
[IO.File]::WriteAllLines((Join-Path $OutDir 'snapshot.du'), @('<dir> 4096 C:\Fixture', '4096 C:\Fixture\file.txt'))

function Invoke-NeoSniffer([string]$Arguments) {
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.FileName = $exe
    $info.Arguments = $Arguments
    $info.WorkingDirectory = $OutDir
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $info.StandardErrorEncoding = [Text.Encoding]::UTF8
    $p = [Diagnostics.Process]::Start($info)
    try {
        $stdout = $p.StandardOutput.ReadToEndAsync()
        $stderr = $p.StandardError.ReadToEndAsync()
        if (!$p.WaitForExit(15000)) {
            $p.Kill()
            throw "CLI did not exit: $Arguments"
        }
        [PSCustomObject]@{ Code = $p.ExitCode; Output = $stdout.Result; Error = $stderr.Result }
    } finally {
        $p.Dispose()
    }
}

$help = Invoke-NeoSniffer 'help'
if ($help.Code -ne 0 -or $help.Output -notmatch 'Usage: NeoSniffer\.exe nogui' -or $help.Error) {
    throw 'Terminal help did not print English usage to stdout'
}
$run = Invoke-NeoSniffer ('nogui scan "{0}" filter "*.txt" export "Simple file list" report.txt load snapshot.du export Summary snapshot.txt' -f $inputDir)
if ($run.Code -ne 0 -or $run.Output -notmatch 'Scanning:' -or $run.Output -notmatch 'Loading snapshot:' -or
    $run.Output -notmatch 'Applying filter:' -or $run.Output -notmatch 'Export completed:') {
    throw "Terminal scan/load/filter/export failed: $($run.Output) $($run.Error)"
}
$report = [IO.File]::ReadAllText((Join-Path $OutDir 'report.txt'))
if (!$report.Contains('keep-' + [char]0x4E2D + '.txt') -or $report.Contains('omit.log')) {
    throw 'The terminal export did not preserve the Unicode path and filter'
}
if ([IO.File]::ReadAllText((Join-Path $OutDir 'snapshot.txt')) -notmatch 'Files\s*:\s*1') {
    throw 'The snapshot report did not contain the expected file'
}
$invalid = Invoke-NeoSniffer 'nogui filter "*.txt"'
$failure = Invoke-NeoSniffer 'nogui load missing.ssx'
if ($invalid.Code -ne 2 -or $invalid.Error -notmatch 'preceding scan or load' -or
    $failure.Code -ne 1 -or $failure.Error -notmatch 'Could not load snapshot') {
    throw 'Terminal errors did not reach stderr with the expected exit status'
}
if (Test-Path (Join-Path $OutDir 'NeoSnifferConfig.xml')) { throw 'Terminal commands created a configuration file' }
Write-Host "CLI smoke passed. Fixture and reports: $OutDir"
