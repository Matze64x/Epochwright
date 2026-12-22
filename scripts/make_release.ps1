# Signs the packages that "cmake --workflow --preset package" made: writes latest.txt next to them, which installed programs read to
# update themselves (src/update/manifest.hpp). With -Publish, it also makes the release on GitHub, where they find it.
param(
	[string]$PrivateKey = (Join-Path $HOME '.epochwright/update_private_key.pem'),
	[string]$Directory = (Join-Path $PSScriptRoot '../build/release/package'),
	[string]$Notes = '',
	[switch]$Publish
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$cmake = Get-Content -Raw (Join-Path $root 'CMakeLists.txt')
function Read-Value([string]$text, [string]$pattern) { if ($text -notmatch $pattern) { throw "$pattern was not found" }; $Matches[1] }
$version = Read-Value $cmake 'project\(engine VERSION (\d+\.\d+\.\d+)'
$product = Read-Value $cmake 'set\(ENGINE_ID "([^"]+)"\)'
$repository = Read-Value $cmake 'set\(ENGINE_UPDATE_URL "https://github\.com/([^/]+/[^/]+)/'
$replayVersion = Read-Value (Get-Content -Raw (Join-Path $root 'src/sim/replay.hpp')) 'replay_version = (\d+);'

$name = "$product-$version-windows-x64"
$installer = Get-Item (Join-Path $Directory "$name.exe")
$zip = Get-Item (Join-Path $Directory "$name.zip")
$hash = (Get-FileHash -Algorithm SHA256 $installer).Hash.ToLowerInvariant()
$content = "product=$product`nversion=$version`nreplay_version=$replayVersion`nfile=$($installer.Name)`nsize=$($installer.Length)`nsha256=$hash`n"

$key = [Security.Cryptography.ECDsa]::Create()
$key.ImportFromPem((Get-Content -Raw $PrivateKey))
$point = $key.ExportParameters($false).Q
$public = [Convert]::ToHexString($point.X + $point.Y).ToLowerInvariant()
if ($public -ne (Get-Content -Raw (Join-Path $root 'cmake/update_public_key.txt')).Trim()) { throw 'The private key does not belong to cmake/update_public_key.txt, so no program would accept this release' }
$signature = [Convert]::ToHexString($key.SignData([Text.Encoding]::UTF8.GetBytes($content), [Security.Cryptography.HashAlgorithmName]::SHA256)).ToLowerInvariant()
$manifest = Join-Path (Resolve-Path $Directory) 'latest.txt'
[IO.File]::WriteAllText($manifest, "signature=$signature`n$content")
"Wrote $manifest for version $version"

if ($Publish)
{
	$gh = (Get-Command gh -ErrorAction SilentlyContinue)?.Source ?? 'C:/Program Files/GitHub CLI/gh.exe'
	& $gh release create "v$version" $installer.FullName $zip.FullName $manifest --repo $repository --title "v$version" --notes $Notes --latest
	if ($LASTEXITCODE -ne 0) { throw 'The release was not published' }
}
