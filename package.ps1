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

$plugin = Get-Item -LiteralPath (Join-Path $Root 'MaxDynamics.asi')
if ($plugin.VersionInfo.ProductName -ne 'MaxDynamics' -or $plugin.VersionInfo.ProductVersion -ne $version -or
    $plugin.VersionInfo.OriginalFilename -ne 'MaxDynamics.asi') {
    throw "Expected MaxDynamics $version in MaxDynamics.asi. Build it again."
}
& (Join-Path $Root 'fetch-asi.ps1')
$loader = Join-Path $Root 'build\asi\dinput.dll'
& (Join-Path $Root 'installer_test.ps1') -UseBuild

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
        Get-LicenceText 'Jolt Physics, built into MaxDynamics.asi' 'third_party\JoltPhysics\LICENSE'
        Get-LicenceText 'MinHook, built into MaxDynamics.asi' 'third_party\minhook\LICENSE.txt'
        Get-LicenceText 'libjpeg-turbo, built into MaxDynamics.asi' 'third_party\libjpeg-turbo\LICENSE.md'
        Get-LicenceText 'Independent JPEG Group' 'third_party\libjpeg-turbo\README.ijg'
        Get-LicenceText 'Ultimate ASI Loader and its dependencies (dinput.dll)' 'third_party\Ultimate-ASI-Loader\NOTICES.txt'
    )
    Write-Text $licences ($text -join "`n")

    $filename = "MaxDynamics-$version.zip"
    $zip = Join-Path $dist $filename
    # Explicit archive paths also work in Windows PowerShell 5.1.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $files = [ordered]@{
        'scripts/MaxDynamics.asi' = $plugin.FullName
        'dinput.dll' = $loader
        'MaxDynamics.txt' = $notes
        'MaxDynamics-licenses.txt' = $licences
    }
    $candidate = Join-Path $stage $filename
    $archive = [IO.Compression.ZipFile]::Open($candidate, 'Create')
    try {
        foreach ($file in $files.GetEnumerator()) {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.Value, $file.Key)
        }
    } finally { $archive.Dispose() }

    # Test the actual archive with the loader and the stand-in engine from build.cmd.
    $fixture = Join-Path $stage 'fixture'
    [IO.Compression.ZipFile]::ExtractToDirectory($candidate, $fixture)
    foreach ($file in $files.GetEnumerator()) {
        $unpacked = Join-Path $fixture $file.Key
        if ((Get-FileHash -LiteralPath $unpacked).Hash -ne (Get-FileHash -LiteralPath $file.Value).Hash) {
            throw "Archive verification failed for $($file.Key)."
        }
    }
    foreach ($name in 'maxpayne.exe','e2mfc.dll') {
        Copy-Item -LiteralPath (Join-Path $Root "build\mod\asi-test\$name") -Destination $fixture
    }
    $ini = Join-Path $fixture 'MaxDynamics.ini'
    Set-Content -LiteralPath $ini -Encoding ASCII -Value @('[Log]', 'Enabled=1')
    $before = (Get-FileHash -LiteralPath $ini).Hash
    Push-Location -LiteralPath $fixture
    try {
        & (Join-Path $fixture 'maxpayne.exe') --loader
        if ($LASTEXITCODE -ne 0) { throw "ASI loader test failed ($LASTEXITCODE)." }
        $sessions = @(Select-String -LiteralPath 'MaxDynamics.log' -SimpleMatch 'ASI: MaxDynamics.asi, driver init 1, scene 1')
        $pluginIni = Join-Path $fixture 'scripts\MaxDynamics.ini'
        if ($sessions.Count -ne 1 -or (Test-Path -LiteralPath $ini) -or
            (Get-FileHash -LiteralPath $pluginIni).Hash -ne $before) {
            throw 'The packaged plugin must start exactly once and keep the settings.'
        }
    } finally { Pop-Location }
    [IO.File]::Copy($candidate, $zip, $true)
    $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    [System.IO.File]::WriteAllText("$zip.sha256", "$hash  $filename`n")
    Write-Host "dist\$filename  sha256 $hash"
} finally {
    if ((Split-Path -Parent ([IO.Path]::GetFullPath($stage))) -eq $dist) {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }
}
exit 0
