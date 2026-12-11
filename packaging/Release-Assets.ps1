$NeoSnifferRepository = 'yssite/neosniffer'
$NeoSnifferWinGet = 'winget/manifests/y/Yssite/NeoSniffer'
$NeoSnifferScoop = 'scoop/neosniffer.json'
$NeoSnifferIdentifier = 'Yssite.NeoSniffer'
$NeoSnifferArchitectures = [ordered]@{ x64 = 0x8664; arm64 = 0xAA64 }

function Get-NeoSnifferRelease([string]$Version) {
    $endpoint = if ($Version) { "tags/v$Version" } else { 'latest' }
    $json = & gh api "repos/$NeoSnifferRepository/releases/$endpoint"
    if ($LASTEXITCODE -ne 0) { throw "Could not read GitHub release ($endpoint)." }
    $release = $json | ConvertFrom-Json
    if ($release.draft -or $release.prerelease -or !$release.published_at -or
        $release.tag_name -cnotmatch '^v[0-9]+\.[0-9]+\.[0-9]+$' -or
        ($Version -and $release.tag_name -cne "v$Version") -or
        $release.html_url -cne "https://github.com/$NeoSnifferRepository/releases/tag/$($release.tag_name)") {
        throw 'Expected a published stable NeoSniffer release.'
    }
    return $release
}

function Get-NeoSnifferPackages($Release, [string]$Directory) {
    $version = $Release.tag_name.Substring(1)
    $packageInfo = [ordered]@{}
    foreach ($arch in $NeoSnifferArchitectures.Keys) {
        $name = "NeoSniffer-$version-win-$arch.zip"
        $asset = @($Release.assets | Where-Object name -CEQ $name)
        if ($asset.Count -ne 1 -or $asset[0].state -ne 'uploaded' -or
            $asset[0].id -le 0 -or $asset[0].size -le 0 -or
            $asset[0].browser_download_url -cne "https://github.com/$NeoSnifferRepository/releases/download/$($Release.tag_name)/$name") {
            throw "The release does not have the expected uploaded asset $name."
        }
        $packageInfo[$arch] = $asset[0]
    }
    & gh release download $Release.tag_name --repo $NeoSnifferRepository --pattern "NeoSniffer-$version-win-*.zip" --dir $Directory | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Could not download the ZIPs for $($Release.tag_name)." }

    foreach ($arch in $NeoSnifferArchitectures.Keys) {
        $asset = $packageInfo[$arch]
        $path = Join-Path $Directory $asset.name
        $sha = (Get-FileHash -LiteralPath $path).Hash.ToLowerInvariant()
        if ((Get-Item -LiteralPath $path).Length -ne $asset.size -or
            ($asset.digest -and $asset.digest -ne "sha256:$sha")) {
            throw "$($asset.name) does not match GitHub's size or SHA-256."
        }

        $zip = [IO.Compression.ZipFile]::OpenRead($path)
        $lengths = @{}
        try {
            $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
            foreach ($entry in $zip.Entries) {
                if ($entry.FullName -match '[\\/:]' -or $entry.FullName -in '.', '..' -or
                    !$names.Add($entry.FullName)) {
                    throw "Expected unique files at the root of $($asset.name)."
                }
            }
            foreach ($exe in 'NeoSniffer.exe', 'NeoSniffer.Mcp.exe') {
                $entry = $zip.GetEntry($exe)
                if (!$entry) { throw "Missing $exe in $($asset.name)." }
                $stream = $entry.Open()
                $pe = [IO.MemoryStream]::new()
                try {
                    $stream.CopyTo($pe)
                    $reader = [IO.BinaryReader]::new($pe)
                    $pe.Position = 0
                    if ($pe.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) {
                        throw "$exe in $($asset.name) has no valid DOS header."
                    }
                    $pe.Position = 0x3c
                    $peOffset = $reader.ReadUInt32()
                    if ($peOffset -gt $pe.Length - 6) { throw "Invalid PE offset in $exe." }
                    $pe.Position = $peOffset
                    if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne $NeoSnifferArchitectures[$arch]) {
                        throw "$exe in $($asset.name) is not a Windows $arch executable."
                    }
                    $lengths[$exe] = $entry.Length
                } finally {
                    $pe.Dispose()
                    $stream.Dispose()
                }
            }
        } finally { $zip.Dispose() }
        $packageInfo[$arch] = @{
            asset_id = $asset.id
            url = $asset.browser_download_url
            sha256 = $sha
            zip_bytes = $asset.size
            gui_bytes = $lengths['NeoSniffer.exe']
            mcp_bytes = $lengths['NeoSniffer.Mcp.exe']
        }
        Write-Host "$($asset.name) $sha"
    }
    return $packageInfo
}
