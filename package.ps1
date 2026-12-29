# Build and test both DLLs, then package them separately in dist\.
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

$packages = @(
    @{ Name = 'MaxDynamics'; Dll = 'd3d8.dll'; Product = 'MaxDynamics'; Jolt = $true },
    @{ Name = 'WidescreenFix'; Dll = 'WidescreenFix.dll'; Product = 'MaxDynamics Widescreen Fix'; Jolt = $false }
)

# Check both products before replacing either archive, including with -SkipBuild.
foreach ($package in $packages) {
    $dll = Get-Item -LiteralPath (Join-Path $Root $package.Dll)
    if ($dll.VersionInfo.ProductName -ne $package.Product -or $dll.VersionInfo.ProductVersion -ne $version) {
        throw "Expected $($package.Product) $version in $($dll.Name). Build it again."
    }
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
    foreach ($package in $packages) {
        $name = $package.Name
        $dll = Join-Path $Root $package.Dll
        $notes = Join-Path $stage "$name.txt"
        $licences = Join-Path $stage "$name-licenses.txt"
        $note = [System.IO.File]::ReadAllText((Join-Path $Root "release\$name.txt"))
        Write-Text $notes ($note.Replace('{version}', $version))
        $text = @(
            Get-LicenceText $package.Product 'LICENSE'
            if ($package.Jolt) {
                Get-LicenceText 'Jolt Physics, built into d3d8.dll' 'third_party\JoltPhysics\LICENSE'
            }
            Get-LicenceText "MinHook, built into $($package.Dll)" 'third_party\minhook\LICENSE.txt'
        )
        Write-Text $licences ($text -join "`n")

        $filename = "$name-$version.zip"
        $zip = Join-Path $dist $filename
        Compress-Archive -LiteralPath $dll,$notes,$licences -DestinationPath $zip -CompressionLevel Optimal -Force
        $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
        [System.IO.File]::WriteAllText("$zip.sha256", "$hash  $filename`n")
        Write-Host "dist\$filename  sha256 $hash"
    }
} finally {
    Get-ChildItem -LiteralPath $stage -File | Remove-Item -Force
    Remove-Item -LiteralPath $stage
}
exit 0
