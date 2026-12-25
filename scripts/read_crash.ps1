# Shows the report of a crash with the functions and lines of the version that it is from:
#   ./scripts/read_crash.ps1 [<directory of the report>]
# Without a directory, it is the newest one of this computer. The symbols of a release are an artifact of its workflow run for 90 days; they are downloaded once, into build/symbols, with GitHub's "gh".
# Those of a program that was built here are next to it, and its reports already have the names.
param(
	[string]$Report,
	[string]$Reader = "$PSScriptRoot/../build/release/src/tools/crash_reader.exe"
)
$ErrorActionPreference = 'Stop'

if (-not $Report) {
	$newest = Get-ChildItem "$env:APPDATA/epochwright/crashes" -Directory -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
	if (-not $newest) { throw 'There is no report on this computer' }
	$Report = $newest.FullName
}
$text = Join-Path $Report 'report.txt'
$first = Get-Content $text -TotalCount 1
if ($first -notmatch '^\S+ (\d+\.\d+\.(\d+))$') { throw "$text doesn't begin with a version" }
$version = $Matches[1]
$run = $Matches[2]
Write-Host "$Report`n"
# only releases have the number of a workflow's run
if ($run -eq '0') {
	Get-Content $text
	return
}
$directory = "$PSScriptRoot/../build/symbols/$version"
if (-not (Test-Path "$directory/epochwright.pdb")) {
	gh run download --name "symbols-$version" --dir $directory
	if ($LASTEXITCODE -ne 0) { throw "The symbols of $version can't be downloaded" }
}
& $Reader $text "$directory/epochwright.pdb"
if ($LASTEXITCODE -ne 0) { throw 'The report can''t be read' }
$commit = gh run list --workflow release.yml --limit 200 --json number,headSha --jq ".[] | select(.number == $run) | .headSha"
if ($commit) { Write-Host "`nThe commit of this version: $commit" }
