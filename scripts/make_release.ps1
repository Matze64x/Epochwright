# Signs the packages of a version: writes latest.txt next to them, which installed programs read to update themselves
# (src/update/manifest.hpp). With -Publish, it also makes the release on GitHub, where they find it. .github/workflows/release.yml
# does this for every push.
param(
	[Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
	[string]$Directory = (Join-Path $PSScriptRoot '../build/release/package'),
	# otherwise the environment variable UPDATE_PRIVATE_KEY has the key itself
	[string]$PrivateKey = (Join-Path $HOME '.epochwright/update_private_key.pem'),
	[switch]$Publish
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$cmake = Get-Content -Raw (Join-Path $root 'CMakeLists.txt')
function Read-Value([string]$text, [string]$pattern) { if ($text -notmatch $pattern) { throw "$pattern was not found" }; $Matches[1] }
$product = Read-Value $cmake 'set\(ENGINE_ID "([^"]+)"\)'
$repository = Read-Value $cmake 'set\(ENGINE_UPDATE_URL "https://github\.com/([^/]+/[^/]+)/'
$replayVersion = Read-Value (Get-Content -Raw (Join-Path $root 'src/sim/replay.hpp')) 'replay_version = (\d+);'

$name = "$product-$Version-windows-x64"
$installer = Get-Item (Join-Path $Directory "$name.exe")
$zip = Get-Item (Join-Path $Directory "$name.zip")
$hash = (Get-FileHash -Algorithm SHA256 $installer).Hash.ToLowerInvariant()
$content = "product=$product`nversion=$Version`nreplay_version=$replayVersion`nfile=$($installer.Name)`nsize=$($installer.Length)`nsha256=$hash`n"

$key = [Security.Cryptography.ECDsa]::Create()
$key.ImportFromPem($env:UPDATE_PRIVATE_KEY ? $env:UPDATE_PRIVATE_KEY : (Get-Content -Raw $PrivateKey))
$point = $key.ExportParameters($false).Q
$public = [Convert]::ToHexString($point.X + $point.Y).ToLowerInvariant()
if ($public -ne (Get-Content -Raw (Join-Path $root 'cmake/update_public_key.txt')).Trim()) { throw 'The private key does not belong to cmake/update_public_key.txt, so no program would accept this release' }
$signature = [Convert]::ToHexString($key.SignData([Text.Encoding]::UTF8.GetBytes($content), [Security.Cryptography.HashAlgorithmName]::SHA256)).ToLowerInvariant()
$manifest = Join-Path (Resolve-Path $Directory) 'latest.txt'
[IO.File]::WriteAllText($manifest, "signature=$signature`n$content")
"Wrote $manifest for version $Version"
if (-not $Publish) { return }

$gh = (Get-Command gh -ErrorAction SilentlyContinue)?.Source ?? 'C:/Program Files/GitHub CLI/gh.exe'
# installed programs ignore what isn't newer
$tags = & $gh release list --repo $repository --limit 100 --json tagName --jq '.[].tagName'
if ($LASTEXITCODE -ne 0) { throw "The releases of $repository can't be read" }
$newest = $tags | Where-Object { $_ -match '^v\d+\.\d+\.\d+$' } | ForEach-Object { [version]$_.Substring(1) } | Sort-Object | Select-Object -Last 1
if ($newest -and [version]$Version -le $newest) { throw "Version $newest is already released, and $Version isn't newer" }
$notes = @"
Needs your own copy of Empire Earth and a graphics card with a driver for Vulkan 1.4.

- ``$name.exe`` installs it for the current user, and then keeps itself up to date.
- ``$name.zip`` runs without being installed, and is never updated.
"@
& $gh release create "v$Version" $installer.FullName $zip.FullName $manifest --repo $repository --target (git -C $root rev-parse HEAD) --title "v$Version" --notes $notes --latest
if ($LASTEXITCODE -ne 0) { throw 'The release was not published' }
