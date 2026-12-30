# Run in the x86 MSVC environment set up by build.cmd. Nothing is fetched at game startup.
$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot 'build\jpeg111'
New-Item -ItemType Directory -Force -Path $root | Out-Null
function Get-VerifiedArchive($url, $hash) {
    $file = Join-Path $root ($url.Split('/')[-1])
    if (!(Test-Path -LiteralPath $file)) {
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile "$file.part"
        if ((Get-FileHash -LiteralPath "$file.part").Hash -ne $hash) { throw "Invalid digest for $url" }
        Move-Item -LiteralPath "$file.part" -Destination $file
    }
    if ((Get-FileHash -LiteralPath $file).Hash -ne $hash) { throw "Invalid digest for $file" }
    return $file
}
$src = Get-VerifiedArchive 'https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.2/libjpeg-turbo-3.2.2.tar.gz' '6D47C2B56790451C118A7A5D6A905C7A0F0CA51BA7ADEAF5321F576D95ED385A'
$asm = Get-VerifiedArchive 'https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/win64/nasm-2.16.03-win64.zip' '3EE4782247BCB874378D02F7EAB4E294A84D3D15F3F6EE2DE2F47A46AA7226E6'
tar.exe -xzf $src -C $root
if ($LASTEXITCODE) { throw 'libjpeg-turbo extraction failed' }
Expand-Archive -LiteralPath $asm -DestinationPath $root -Force
$cmake = (Get-Command cmake.exe -ErrorAction SilentlyContinue).Source
if (!$cmake) {
    $cmake = Get-ChildItem 'C:\Program Files*\Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' | Select-Object -First 1 -ExpandProperty FullName
}
if (!$cmake) { throw 'Install CMake or the Visual Studio C++ CMake tools.' }
$nasm = Join-Path $root 'nasm-2.16.03\nasm.exe'
& $cmake -S "$root\libjpeg-turbo-3.2.2" -B "$root\native" -G 'NMake Makefiles' "-DCMAKE_ASM_NASM_COMPILER=$nasm" -DCMAKE_BUILD_TYPE=Release -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_CRT_DLL=OFF -DWITH_SIMD=ON -DREQUIRE_SIMD=ON -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF
if ($LASTEXITCODE) { throw 'libjpeg-turbo configuration failed' }
& $cmake --build "$root\native" --target jpeg-static
if ($LASTEXITCODE) { throw 'libjpeg-turbo build failed' }
