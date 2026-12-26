# Builds the mod, runs its tests and packs the release archive into dist\.
# The archive holds what a player copies into the game folder, nothing else.
param([switch]$SkipBuild)

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot

$header = [System.IO.File]::ReadAllText((Join-Path $Root 'src\version.h'))
if ($header -notmatch '#define MAXDYNAMICS_VERSION "([^"]+)"') { throw 'There is no version in src\version.h.' }
$version = $Matches[1]

if (-not $SkipBuild) {
    & (Join-Path $Root 'build.cmd')
    if ($LASTEXITCODE -ne 0) { throw 'The build failed.' }
}
$dll = Join-Path $Root 'd3d8.dll'
if (-not (Test-Path -LiteralPath $dll)) { throw 'd3d8.dll is not built.' }
$info = (Get-Item -LiteralPath $dll).VersionInfo
if ($info.ProductName -ne 'MaxDynamics') { throw 'Expected a MaxDynamics build of d3d8.dll. Build it again.' }
$built = $info.ProductVersion
if ($built -ne $version) { throw "d3d8.dll says '$built', src\version.h says '$version'. Build it again." }

$dist = Join-Path $Root 'dist'
$stage = Join-Path $dist 'stage'
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

function Write-Text([string]$Path, [string]$Text) {
    # Windows line ends, so that any Notepad shows the lines.
    [System.IO.File]::WriteAllText($Path, ($Text -replace "`r?`n", "`r`n"))
}

Copy-Item -LiteralPath $dll -Destination $stage

$note = [System.IO.File]::ReadAllText((Join-Path $Root 'release\MaxDynamics.txt')).Replace('{version}', $version)
Write-Text (Join-Path $stage 'MaxDynamics.txt') $note

# The licences ask for their text to travel with the compiled file.
$licences = @(
    @('MaxDynamics', 'LICENSE'),
    @('Jolt Physics, built into d3d8.dll', 'third_party\JoltPhysics\LICENSE'),
    @('MinHook, built into d3d8.dll', 'third_party\minhook\LICENSE.txt')
)
$text = foreach ($part in $licences) {
    $body = [System.IO.File]::ReadAllText((Join-Path $Root $part[1])).Trim()
    "$($part[0])`n$('=' * $part[0].Length)`n`n$body`n`n"
}
Write-Text (Join-Path $stage 'MaxDynamics-licenses.txt') ($text -join "`n")

$name = "MaxDynamics-$version.zip"
$zip = Join-Path $dist $name
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal
Remove-Item -LiteralPath $stage -Recurse -Force

$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLower()
[System.IO.File]::WriteAllText("$zip.sha256", "$hash  $name`n")
Write-Host "dist\$name  sha256 $hash"
exit 0
