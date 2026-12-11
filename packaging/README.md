# Packaging

NeoSniffer uses the same portable x64 and ARM64 release archives for WinGet and Scoop.

## WinGet

Package ID: `Yssite.NeoSniffer`

Manifests are maintained in `winget/manifests/`.

- [WinGet community repository](https://github.com/microsoft/winget-pkgs)
- [WinGet Manifest Creator](https://github.com/microsoft/winget-create)

Both executables are available through PATH. The package uses `ArchiveBinariesDependOnPath` to keep the GUI, MCP server, and portable configuration in the same directory. Generated manifests use schema 1.28.0, as requested by the current [WinGet PR checklist](https://github.com/microsoft/winget-pkgs/blob/master/.github/PULL_REQUEST_TEMPLATE.md). WinGet defaults to a per-user installation for portable packages and chooses the scope itself. [Portable package scope](https://github.com/microsoft/winget-cli/blob/master/doc/specs/%23182%20-%20Support%20for%20installation%20of%20portable%20standalone%20apps.md#scope-behavior)

After installing, launch `NeoSniffer.exe` from a new terminal or create a shortcut in **Settings → General**. Disable Explorer context menu integration before uninstalling. Use `--preserve` to retain the configuration. If a previous package location still owns the menu, use **Force Unregister** and confirm in Settings. Remove any shortcut you created in Settings manually after uninstalling.

## Scoop

Manifest: `scoop/neosniffer.json`

The manifest supports x64 and ARM64, command aliases, Start menu shortcuts, and automatic version detection.

Configuration is backed up and restored across upgrades. Regular uninstall retains the configuration; `--purge` removes it.

Close NeoSniffer and any running MCP instances before upgrading.

## Publish v1.4.1

The commands below use the x64 and ARM64 ZIPs reviewed in `out/test-v1.4.1`. Stage the release source and review it before creating the commit. Run the push and publication commands only after approval.

```powershell
git add -- src README.md README_CN.md CHANGELOG.md docs/ARCHITECTURE.md docs/DESIGN.md docs/FORMATS.md docs/TESTING.md packaging
git diff --cached --check
git diff --cached --stat
git commit -m "Release NeoSniffer 1.4.1"
git tag -a v1.4.1 -m "NeoSniffer 1.4.1"
git push --atomic origin HEAD:master refs/tags/v1.4.1

$stage = '.\out\test-v1.4.1'
$zips = @("$stage\NeoSniffer-1.4.1-win-x64.zip", "$stage\NeoSniffer-1.4.1-win-arm64.zip")
gh release create v1.4.1 @zips --repo yssite/neosniffer --verify-tag --draft --title "NeoSniffer v1.4.1" --notes-file "$stage\RELEASE-NOTES.md"
if ($LASTEXITCODE) { throw 'Could not create the draft release.' }
$release = gh release view v1.4.1 --repo yssite/neosniffer --json assets | ConvertFrom-Json
if ($LASTEXITCODE) { throw 'Could not read the draft release assets.' }
foreach ($zip in $zips) {
    $name = Split-Path -Leaf $zip
    $asset = $release.assets | Where-Object name -EQ $name
    $sha = (Get-FileHash -LiteralPath $zip).Hash.ToLowerInvariant()
    if ($asset.state -ne 'uploaded' -or $asset.digest -ne "sha256:$sha") {
        throw "Uploaded asset does not match $name."
    }
}
gh release edit v1.4.1 --repo yssite/neosniffer --draft=false --latest
```

## Release validation

Release tags and archive names follow this convention:

- `v<version>`
- `NeoSniffer-<version>-win-x64.zip`
- `NeoSniffer-<version>-win-arm64.zip`

After the stable GitHub Release with both ZIPs is public, run this from the repository root in PowerShell 7.4 or newer with `gh`, Git, WinGet, Scoop and Python available on PATH.

```powershell
.\packaging\Update-Distribution.ps1 -Version 1.4.1 -DryRun
.\packaging\Update-Distribution.ps1 -Version 1.4.1
```

Omit `-Version` to use the latest stable release, which is also what Scoop and the website discover. The script checks both downloaded ZIPs against GitHub, computes SHA-256, verifies the root layout and the architecture of each executable, and calls `Test-Release.ps1` for WinGet validation, the Scoop schema, and Scoop's `checkver` / `autoupdate`. It uses the existing local WinGet manifest set as the template and keeps the Scoop lifecycle scripts.

The default website path is the sibling `neosniffer-website` checkout. Use `-WebsitePath` for a different checkout or `-SkipWebsite` to update packages alone. The script runs the online and offline website builds in a temporary copy. It checks that the cache matches the selected release, both ZIPs and both architectures, and that the online and offline pages agree. It updates only the website's tracked `data/release.json`. Run `python build.py --offline` in the website checkout if you also need local `dist/` output.

The script displays diffs after validation. `-DryRun` keeps both working trees unchanged. A normal run applies the verified local files and restores earlier writes if applying a later file fails. Release creation, commits, pushes, deployment and PR submission are separate steps.

Run `.\packaging\Test-Release.ps1 -PreviousVersion 1.4.0` to repeat package validation for the v1.4.1 update.

For the first WinGet submission, check for [existing packages and open PRs](https://github.com/microsoft/winget-pkgs/blob/master/doc/Authoring.md#first-steps). Test the generated manifest with `winget install --manifest $manifest` in an isolated Windows environment with local manifests enabled. Submit the single version directory after reviewing it.

```powershell
$manifest = '.\packaging\winget\manifests\y\Yssite\NeoSniffer\1.4.1'
winget search --id Yssite.NeoSniffer -e --source winget
winget validate --manifest $manifest
# After reviewing the installation and approving the PR
wingetcreate submit $manifest
```

Once the ID is in the community repository, `wingetcreate update Yssite.NeoSniffer --version <version> --urls '<x64-url>|x64' '<arm64-url>|arm64'` can generate an update from the published manifest. `Update-Manifests.ps1` remains available to update both local distributions together.

See [TESTING.md](../docs/TESTING.md) for compatibility and regression testing.
