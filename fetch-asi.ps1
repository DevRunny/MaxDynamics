# The official Win32 loader also supports the DirectInput name used by Max Payne.
# Pin the complete release asset and its binary. Never use an unverified cache.
$ErrorActionPreference = 'Stop'
$version = '10.1.5'
$url = "https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/v$version/Ultimate-ASI-Loader-NoPDB.zip"
$zipHash = '54d00116f1ffce1b6898fcb87fbc93b6c3eed7dc1ca49dadd06561001a1e33a3'
$dllHash = '43ca83a1fb447369d623042a2b790b06d11ffda379d848366433c643d6e11b52'
$cache = Join-Path $PSScriptRoot 'build\asi'
$zip = Join-Path $cache "Ultimate-ASI-Loader-NoPDB-$version.zip"
$dll = Join-Path $cache 'dinput.dll'
[IO.Directory]::CreateDirectory($cache) | Out-Null

function Test-LoaderHash([string]$Path, [string]$Expected) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and
        ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -eq $Expected)
}

if (Test-LoaderHash $dll $dllHash) { return }
if (-not (Test-LoaderHash $zip $zipHash)) {
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip
    if (-not (Test-LoaderHash $zip $zipHash)) { throw "Ultimate ASI Loader $version archive checksum mismatch." }
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    $entry = $archive.GetEntry('dinput8.dll')
    if (-not $entry) { throw 'Missing Win32 loader in archive.' }
    [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dll, $true)
} finally {
    $archive.Dispose()
}
if (-not (Test-LoaderHash $dll $dllHash)) { throw "Ultimate ASI Loader $version DLL checksum mismatch." }
