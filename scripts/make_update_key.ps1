# Makes the pair of keys that updates are signed with. Needed only once: programs that are already installed accept nothing else, so
# without the private key they can't be updated anymore. It never goes into git; keep a copy of it somewhere safe.
param([string]$PrivateKey = (Join-Path $HOME '.epochwright/update_private_key.pem'))
$ErrorActionPreference = 'Stop'
if (Test-Path $PrivateKey) { throw "There already is a key: $PrivateKey" }
$directory = Split-Path $PrivateKey
New-Item -ItemType Directory -Force $directory | Out-Null
$key = [Security.Cryptography.ECDsa]::Create([Security.Cryptography.ECCurve+NamedCurves]::nistP256)
Set-Content -NoNewline -Path $PrivateKey -Value $key.ExportPkcs8PrivateKeyPem()
# only for the user
if ($IsWindows) { icacls $PrivateKey /inheritance:r /grant:r "$([Security.Principal.WindowsIdentity]::GetCurrent().Name):F" | Out-Null }
else { chmod 600 $PrivateKey }
$point = $key.ExportParameters($false).Q
$public = [Convert]::ToHexString($point.X + $point.Y).ToLowerInvariant()
Set-Content -Path (Join-Path $PSScriptRoot '../cmake/update_public_key.txt') -Value $public
"The private key is $PrivateKey, the public one is in cmake/update_public_key.txt"
