param(
    [string]$Exe = (Join-Path (Split-Path -Parent $PSScriptRoot) 'out\NeoSniffer.Mcp.exe')
)

$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ('neosniffer-mcp-' + [guid]::NewGuid())
$sample = Join-Path $root ([char]::ConvertFromUtf32(0x1F4C1))
$null = New-Item -ItemType Directory -Path $sample
$file = Join-Path $sample 'report.txt'
$blockedExport = Join-Path $root 'should-not-exist.txt'
$isolatedExe = Join-Path $root 'NeoSniffer.Mcp.exe'
$process = New-Object Diagnostics.Process
$started = $false
$ranked = @()

function Exchange([string]$line) {
    $process.StandardInput.WriteLine($line)
    $process.StandardInput.Flush()
    $response = $process.StandardOutput.ReadLineAsync()
    if (!$response.Wait(5000) -or $null -eq $response.Result) { throw 'No MCP response' }
    return ($response.Result | ConvertFrom-Json)
}
function CallTool($id, $name, $arguments) {
    $request = @{
        jsonrpc = '2.0'; id = $id; method = 'tools/call'
        params = @{ name = $name; arguments = $arguments }
    } | ConvertTo-Json -Depth 5 -Compress
    # Exercise clients that escape supplementary-plane characters in JSON.
    return (Exchange ($request.Replace([char]::ConvertFromUtf32(0x1F4C1), '\uD83D\uDCC1')))
}

try {
    [IO.File]::WriteAllBytes($file, [byte[]](1,2,3))
    Copy-Item -LiteralPath $Exe -Destination $isolatedExe
    $process.StartInfo.FileName = $isolatedExe
    $process.StartInfo.UseShellExecute = $false
    $process.StartInfo.CreateNoWindow = $true
    $process.StartInfo.RedirectStandardInput = $true
    $process.StartInfo.RedirectStandardOutput = $true
    $process.StartInfo.StandardOutputEncoding = New-Object Text.UTF8Encoding($false, $true)
    $started = $process.Start()

    $initialized = Exchange '{"jsonrpc":"2.0","id":"\uD83D\uDCC1","method":"initialize"}'
    if ($initialized.id -ne [char]::ConvertFromUtf32(0x1F4C1) -or !$initialized.result.protocolVersion) {
        throw 'Initialize did not preserve the Unicode ID'
    }
    $process.StandardInput.WriteLine('{"jsonrpc":"2.0","method":"notifications/initialized"}')
    $tools = Exchange '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
    if ($tools.id -ne 2 -or $tools.result.tools.Count -ne 11) { throw 'Unexpected tools/list result' }
    $invalid = Exchange '{"jsonrpc":'
    if ($invalid.error.code -ne -32700) { throw 'Malformed request did not get a parse error' }
    $oversized = Exchange (' ' * (4MB + 1))
    if ($oversized.error.message -ne 'Request too large') { throw 'Request-size limit did not apply' }
    $missing = Exchange '{"jsonrpc":"2.0","id":3,"method":"unknown"}'
    if ($missing.id -ne 3 -or $missing.error.code -ne -32601) { throw 'Unknown method did not return its error and ID' }

    $scan = CallTool 4 'scan' @{ path = $sample }
    if ($scan.result.isError -or ($scan.result.content[0].text | ConvertFrom-Json).files -ne 1) {
        throw 'Could not scan the isolated Unicode path'
    }
    $summary = $scan.result.content[0].text | ConvertFrom-Json
    if ($summary.scan_mode -ne 'fast' -or $summary.incomplete_directories -ne 0) {
        throw 'Missing scan method or directory completeness'
    }
    $added = Join-Path $sample 'added.bin'
    [IO.File]::WriteAllBytes($added, [byte[]](4,5))
    $cached = CallTool 5 'tree' @{ path = $sample }
    if ($cached.result.isError -or $cached.result.content[0].text -match 'added.bin') { throw 'Cached tree changed unexpectedly' }
    $refresh = CallTool 6 'scan' @{ path = $sample }
    if ($refresh.result.isError -or ($refresh.result.content[0].text | ConvertFrom-Json).files -ne 2) {
        throw 'Explicit scan did not refresh the cache'
    }
    $export = CallTool 7 'export_report' @{ path = $sample; output = $blockedExport }
    if (!$export.result.isError -or (Test-Path -LiteralPath $blockedExport) -or (Get-Item -LiteralPath $file).Length -ne 3) {
        throw 'MCP export did not preserve the read-only boundary'
    }
    foreach ($i in 1..32) {
        $path = Join-Path $sample ('item-{0:D2}.dat' -f $i)
        $ranked += $path
        [IO.File]::WriteAllBytes($path, (New-Object byte[] ($i * 4096)))
    }
    $null = CallTool 8 'scan' @{ path = $sample }
    $search = CallTool 9 'search' @{ path = $sample; filter = '*.dat'; limit = 1 }
    $result = $search.result.content[0].text | ConvertFrom-Json
    if ($result.count -ne 1 -or $result.items[0].name -ne 'item-32.dat') {
        throw 'Search did not consider all matching files before applying the limit'
    }
    Write-Host 'MCP smoke passed (handshake, 11 tools, request errors and recovery, Unicode, cache refresh, read-only export).'
} finally {
    if ($started -and !$process.HasExited) {
        $process.StandardInput.Close()
        if (!$process.WaitForExit(2000)) { $process.Kill(); $process.WaitForExit() }
    }
    $process.Dispose()
    foreach ($path in $ranked) { if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path } }
    foreach ($path in @($blockedExport, $added, $file, $isolatedExe, $sample, $root)) {
        if ($path -and (Test-Path -LiteralPath $path)) { Remove-Item -LiteralPath $path }
    }
}
