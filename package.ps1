# Build and test MaxDynamics, then write the archive and checksum to dist\.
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

$dll = Get-Item -LiteralPath (Join-Path $Root 'd3d8.dll')
if ($dll.VersionInfo.ProductName -ne 'MaxDynamics' -or $dll.VersionInfo.ProductVersion -ne $version) {
    throw "Expected MaxDynamics $version in d3d8.dll. Build it again."
}

function Write-Text([string]$Path, [string]$Text) {
    # Windows line ends, so that any Notepad shows the lines.
    [System.IO.File]::WriteAllText($Path, ($Text -replace "`r?`n", "`r`n"))
}

function Get-LicenceText([string]$Title, [string]$File) {
    $body = [System.IO.File]::ReadAllText((Join-Path $Root $File)).Trim()
    "$Title`n$('=' * $Title.Length)`n`n$body`n`n"
}

$dist = Join-Path $Root 'dist'
$stage = Join-Path $dist ([System.IO.Path]::GetRandomFileName())
New-Item -ItemType Directory -Path $stage -Force | Out-Null
try {
    $notes = Join-Path $stage 'MaxDynamics.txt'
    $licences = Join-Path $stage 'MaxDynamics-licenses.txt'
    $note = [System.IO.File]::ReadAllText((Join-Path $Root 'release\MaxDynamics.txt'))
    Write-Text $notes ($note.Replace('{version}', $version))
    $text = @(
        Get-LicenceText 'MaxDynamics' 'LICENSE'
        Get-LicenceText 'Jolt Physics, built into d3d8.dll' 'third_party\JoltPhysics\LICENSE'
        Get-LicenceText 'MinHook, built into d3d8.dll' 'third_party\minhook\LICENSE.txt'
        Get-LicenceText 'libjpeg-turbo, built into d3d8.dll' 'third_party\libjpeg-turbo\LICENSE.md'
        Get-LicenceText 'Independent JPEG Group' 'third_party\libjpeg-turbo\README.ijg'
    )
    Write-Text $licences ($text -join "`n")

    $filename = "MaxDynamics-$version.zip"
    $zip = Join-Path $dist $filename
    Compress-Archive -LiteralPath $dll.FullName,$notes,$licences -DestinationPath $zip -CompressionLevel Optimal -Force
    $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    [System.IO.File]::WriteAllText("$zip.sha256", "$hash  $filename`n")
    Write-Host "dist\$filename  sha256 $hash"
} finally {
    Get-ChildItem -LiteralPath $stage -File | Remove-Item -Force
    Remove-Item -LiteralPath $stage
}
exit 0
