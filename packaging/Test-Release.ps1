#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$PreviousVersion,
    [string]$ManifestRoot = $PSScriptRoot,
    [System.Collections.IDictionary]$VerifiedPackages
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Release-Assets.ps1')

$scoopManifestPath = Join-Path $ManifestRoot $NeoSnifferScoop
$scoopManifest = Get-Content -Raw -LiteralPath $scoopManifestPath | ConvertFrom-Json
$version = $scoopManifest.version
$wingetDir = Join-Path $ManifestRoot "$NeoSnifferWinGet/$version"
$wingetInstaller = Get-Content -Raw -LiteralPath "$wingetDir/$NeoSnifferIdentifier.installer.yaml"
$scoopHome = & scoop prefix scoop
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath "$scoopHome/bin/checkver.ps1")) {
    throw 'Install Scoop or make it available on PATH.'
}

& winget validate --manifest $wingetDir --output-locale en-US
if ($LASTEXITCODE -ne 0) { throw 'WinGet validation failed.' }

$temp = [IO.Directory]::CreateTempSubdirectory('neosniffer-release-')
try {
    if (!$VerifiedPackages) {
        $release = Get-NeoSnifferRelease $version
        $VerifiedPackages = Get-NeoSnifferPackages $release $temp.FullName
    }

    $schema = Join-Path $temp.FullName 'schema.json'
    Invoke-WebRequest 'https://raw.githubusercontent.com/ScoopInstaller/Scoop/master/schema.json' -OutFile $schema
    if (!(Test-Json -LiteralPath $scoopManifestPath -SchemaFile $schema)) { throw 'Invalid Scoop manifest.' }

    foreach ($architecture in $NeoSnifferArchitectures.Keys) {
        $name = "NeoSniffer-$version-win-$architecture.zip"
        $asset = $VerifiedPackages[$architecture]
        $scoopArchitecture = if ($architecture -eq 'x64') { '64bit' } else { 'arm64' }
        $entry = $scoopManifest.architecture.$scoopArchitecture
        if (!$asset -or $entry.hash -ne $asset.sha256 -or $entry.url -cne $asset.url) {
            throw "GitHub and Scoop disagree about $name."
        }
        $wingetEntry = "(?m)^- Architecture: $architecture\r?\n" +
            "  InstallerUrl: $([regex]::Escape($asset.url))\r?\n  InstallerSha256: $($asset.sha256)\r?$"
        if ($wingetInstaller -notmatch $wingetEntry) { throw "WinGet URL or hash mismatch for $name." }

    }

    $manifestCopy = Join-Path $temp.FullName 'neosniffer.json'
    Copy-Item -LiteralPath $scoopManifestPath -Destination $manifestCopy
    $checkver = Join-Path $scoopHome 'bin/checkver.ps1'
    if ($PreviousVersion) {
        & $checkver -App $manifestCopy -Version $PreviousVersion -Update -ThrowError
        if ((Get-Content -Raw -LiteralPath $manifestCopy | ConvertFrom-Json).version -ne $PreviousVersion) {
            throw "Could not prepare Scoop v$PreviousVersion for the update test."
        }
        & $checkver -App $manifestCopy -Update -ThrowError
    } else {
        & $checkver -App $manifestCopy -ForceUpdate -ThrowError
    }
    $updated = Get-Content -Raw -LiteralPath $manifestCopy | ConvertFrom-Json
    if ($updated.version -ne $version) { throw "Scoop detected $($updated.version) instead of $version." }
    foreach ($architecture in '64bit', 'arm64') {
        $expected = $scoopManifest.architecture.$architecture
        $actual = $updated.architecture.$architecture
        if ($actual.url -cne $expected.url -or $actual.hash -ne $expected.hash) {
            throw "Scoop autoupdate differs from the checked-in $architecture entry."
        }
    }
    Write-Host 'WinGet, Scoop, release ZIPs and Scoop autoupdate agree.'
} finally {
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\', '/')
    $resolved = (Resolve-Path -LiteralPath $temp.FullName).Path
    if ((Split-Path -Parent $resolved) -ieq $tempRoot -and $resolved -ieq $temp.FullName) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
