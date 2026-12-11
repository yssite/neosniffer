#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+$')]
    [string]$Version,
    [string]$WebsitePath,
    [switch]$SkipWebsite,
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
. (Join-Path $PSScriptRoot 'Release-Assets.ps1')

function Set-ManifestField([string]$Yaml, [string]$Name, [string]$Value) {
    $field = "${Name}: $Value"
    $pattern = "(?m)^${Name}:[^\r\n]*"
    if ($Yaml -cmatch $pattern) { return $Yaml -creplace $pattern, $field }
    $newline = if ($Yaml.Contains("`r`n")) { "`r`n" } else { "`n" }
    return $Yaml -creplace '(?m)^(ManifestType:)', ($field + $newline + '$1')
}

function Add-ShortcutInstallationNotes([string]$Yaml, [string]$Locale) {
    if ($Locale -eq 'en-US') {
        $old = 'Run NeoSniffer.exe from a new terminal.'
        $intro = 'After installation, run NeoSniffer.exe from a new terminal or create Start menu and desktop shortcuts in Settings > General.'
        $uninstall = 'Remove shortcuts created in Settings manually after uninstalling.'
    } else {
        $old = '安装后可在新终端中运行 NeoSniffer.exe。'
        $intro = '安装后可在新终端中运行 NeoSniffer.exe，也可在「设置 → 常规」中创建开始菜单和桌面快捷方式。'
        $uninstall = '卸载后请手动移除在设置中创建的快捷方式。'
    }
    $Yaml = $Yaml -creplace "(?m)^  $([regex]::Escape($old))\r?\n", ''
    $newline = if ($Yaml.Contains("`r`n")) { "`r`n" } else { "`n" }
    $Yaml = $Yaml -creplace '(?m)^(InstallationNotes: \|-\r?\n)', ('$1  ' + $intro + $newline)
    return $Yaml -creplace '(?m)^(InstallationNotes: \|-\r?\n(?:  [^\r\n]*\r?\n)+)', ('$1  ' + $uninstall + $newline)
}

function Assert-WebsiteRelease([string]$Cache, $Release, $Packages) {
    if (!(Test-Path -LiteralPath $Cache -PathType Leaf)) { throw 'The website did not write a release cache.' }
    $data = Get-Content -Raw -LiteralPath $Cache | ConvertFrom-Json -AsHashtable
    if ($data.tag -cne $Release.tag_name -or $data.url -cne $Release.html_url -or
        !$data.published_at -or ([DateTimeOffset]$data.published_at) -ne ([DateTimeOffset]$Release.published_at) -or
        $data.packages.Count -ne $Packages.Count) {
        throw "The website cache does not match $($Release.tag_name). The online build may have used a different release or fallen back."
    }
    foreach ($arch in $Packages.Keys) {
        if (!$data.packages[$arch]) { throw "The website cache is missing $arch." }
        foreach ($field in $Packages[$arch].Keys) {
            if ($data.packages[$arch][$field] -cne $Packages[$arch][$field]) {
                throw "The website cache differs for $arch ($field)."
            }
        }
    }
}

function Set-DistributionFile([string]$Path, [byte[]]$Bytes) {
    $directory = Split-Path -Parent $Path
    $null = [IO.Directory]::CreateDirectory($directory)
    $temporary = Join-Path $directory ".neosniffer-$([guid]::NewGuid()).tmp"
    try {
        [IO.File]::WriteAllBytes($temporary, $Bytes)
        [IO.File]::Move($temporary, $Path, $true)
    } finally {
        if ([IO.File]::Exists($temporary)) { [IO.File]::Delete($temporary) }
    }
}

$release = Get-NeoSnifferRelease $Version
$version = $release.tag_name.Substring(1)
$scoopPath = Join-Path $PSScriptRoot $NeoSnifferScoop
$scoop = Get-Content -Raw -LiteralPath $scoopPath | ConvertFrom-Json -AsHashtable
$previous = $scoop.version
if ([version]$version -lt [version]$previous) { throw "The manifests are already at v$previous." }
$wingetPath = Join-Path $PSScriptRoot "$NeoSnifferWinGet/$version"
$template = $wingetPath
if (!(Test-Path -LiteralPath $template -PathType Container)) {
    $template = Join-Path $PSScriptRoot "$NeoSnifferWinGet/$previous"
}

if (!$SkipWebsite) {
    if (!$WebsitePath) {
        $WebsitePath = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'neosniffer-website'
    }
    if (!(Test-Path -LiteralPath (Join-Path $WebsitePath 'build.py') -PathType Leaf)) {
        throw "Website not found at '$WebsitePath'. Specify -WebsitePath or use -SkipWebsite."
    }
    $WebsitePath = (Resolve-Path -LiteralPath $WebsitePath).Path
}

$stage = [IO.Directory]::CreateTempSubdirectory('neosniffer-distribution-')
try {
    $packages = Get-NeoSnifferPackages $release $stage.FullName
    $wingetStage = Join-Path $stage.FullName "$NeoSnifferWinGet/$version"
    $scoopStage = Join-Path $stage.FullName $NeoSnifferScoop
    $null = New-Item -ItemType Directory -Path $wingetStage, (Split-Path -Parent $scoopStage)
    foreach ($arch in $packages.Keys) {
        $key = if ($arch -eq 'x64') { '64bit' } else { 'arm64' }
        $scoop.architecture[$key].url = $packages[$arch].url
        $scoop.architecture[$key].hash = $packages[$arch].sha256
    }
    $scoop.version = $version
    $scoop | ConvertTo-Json -Depth 16 | Set-Content -LiteralPath $scoopStage -Encoding utf8NoBOM
    $changes = @(@{ Source = $scoopStage; Path = $scoopPath })

    $releaseDate = ([DateTimeOffset]$release.published_at).UtcDateTime.ToString('yyyy-MM-dd')
    foreach ($suffix in '.yaml', '.installer.yaml', '.locale.en-US.yaml', '.locale.zh-CN.yaml') {
        $name = "$NeoSnifferIdentifier$suffix"
        $yaml = Get-Content -Raw -LiteralPath (Join-Path $template $name)
        $yaml = $yaml -creplace '(?m)^PackageVersion: [^\r\n]+', "PackageVersion: $version"
        $yaml = $yaml -creplace '(winget-manifest\.\w+\.)[\d.]+(\.schema\.json)', '${1}1.28.0$2'
        $yaml = $yaml -creplace '(?m)^ManifestVersion: [\d.]+', 'ManifestVersion: 1.28.0'
        if ($suffix -eq '.installer.yaml') {
            # WinGet selects the scope for portable archives and defaults to the current user.
            $yaml = $yaml -creplace '(?m)^Scope: user\r?\n', ''
            $yaml = Set-ManifestField $yaml 'ReleaseDate' $releaseDate
            foreach ($arch in $packages.Keys) {
                $entry = "(?m)^(- Architecture: $arch\r?\n  InstallerUrl: )[^\r\n]+(\r?\n  InstallerSha256: )[a-fA-F0-9]{64}(?=\r?$)"
                if ($yaml -cnotmatch $entry) { throw "Missing $arch installer in $name." }
                $asset = $packages[$arch]
                $yaml = [regex]::Replace($yaml, $entry, { param($match)
                    $match.Groups[1].Value + $asset.url + $match.Groups[2].Value + $asset.sha256.ToUpperInvariant()
                })
            }
        } elseif ($suffix -match '^\.locale\.(.+)\.yaml$' -and
            [version](Split-Path -Leaf $template) -lt [version]'1.4.1' -and [version]$version -ge [version]'1.4.1') {
            $yaml = Add-ShortcutInstallationNotes $yaml $Matches[1]
        }
        if ($suffix.StartsWith('.locale.')) {
            $yaml = Set-ManifestField $yaml 'ReleaseNotesUrl' $release.html_url
        }
        $source = Join-Path $wingetStage $name
        Set-Content -LiteralPath $source -Value $yaml -Encoding utf8NoBOM -NoNewline
        $changes += @{ Source = $source; Path = Join-Path $wingetPath $name }
    }
    $test = @{ ManifestRoot = $stage.FullName; VerifiedPackages = $packages }
    if ($previous -ne $version) { $test.PreviousVersion = $previous }
    & (Join-Path $PSScriptRoot 'Test-Release.ps1') @test

    if (!$SkipWebsite) {
        $siteStage = Join-Path $stage.FullName 'website'
        $null = New-Item -ItemType Directory -Path $siteStage
        $inputs = 'build.py', 'releases.py', 'site.json', 'page.html', '404.html', '_headers', 'assets', 'locales', 'demo'
        Copy-Item -LiteralPath ($inputs | ForEach-Object { Join-Path $WebsitePath $_ }) -Destination $siteStage -Recurse
        $siteCache = Join-Path $WebsitePath 'data/release.json'
        $stagedCache = Join-Path $siteStage 'data/release.json'
        if (Test-Path -LiteralPath $siteCache -PathType Leaf) {
            $null = New-Item -ItemType Directory -Path (Split-Path -Parent $stagedCache)
            Copy-Item -LiteralPath $siteCache -Destination $stagedCache
        }
        Push-Location -LiteralPath $siteStage
        try {
            & python build.py
            if ($LASTEXITCODE -ne 0) { throw 'Online website build failed.' }
            Assert-WebsiteRelease $stagedCache $release $packages
            $pages = 'dist/index.html', 'dist/zh/index.html'
            $online = $pages | Get-FileHash
            & python build.py --offline
            if ($LASTEXITCODE -ne 0) { throw 'Offline website build failed.' }
            $offline = $pages | Get-FileHash
            if (Compare-Object $online $offline -Property Path, Hash) {
                throw 'The online and offline website pages differ.'
            }
        } finally { Pop-Location }
        $changes += @{ Source = $stagedCache; Path = $siteCache }
    }

    $changes = @($changes | Where-Object {
        ![IO.File]::Exists($_.Path) -or
        (Get-FileHash -LiteralPath $_.Path).Hash -ne (Get-FileHash -LiteralPath $_.Source).Hash
    })
    foreach ($change in $changes) {
        $old = if ([IO.File]::Exists($change.Path)) { $change.Path } else { '/dev/null' }
        & git --no-pager diff --no-index -- $old $change.Source
        if ($LASTEXITCODE -gt 1) { throw "Could not show diff for $($change.Path)." }
    }
    if ($DryRun) {
        Write-Host "Dry run verified v$version. The working trees were not updated."
        exit 0
    }

    # Commit the small set of validated files. Roll back earlier writes if a later one fails.
    $applied = [Collections.Generic.List[hashtable]]::new()
    try {
        foreach ($change in $changes) {
            $change.Original = $null
            if ([IO.File]::Exists($change.Path)) { $change.Original = [IO.File]::ReadAllBytes($change.Path) }
            Set-DistributionFile $change.Path ([IO.File]::ReadAllBytes($change.Source))
            $applied.Add($change)
        }
    } catch {
        for ($i = $applied.Count - 1; $i -ge 0; $i--) {
            $change = $applied[$i]
            try {
                if ($null -eq $change.Original) { [IO.File]::Delete($change.Path) }
                else { Set-DistributionFile $change.Path $change.Original }
            } catch { Write-Warning "Could not restore '$($change.Path)': $_" }
        }
        throw
    }
    Write-Host "Verified v$version and applied $($changes.Count) local file updates."
} finally {
    $resolved = (Resolve-Path -LiteralPath $stage.FullName).Path
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\', '/')
    if ((Split-Path -Parent $resolved) -ieq $tempRoot -and $resolved -ieq $stage.FullName) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
exit 0
