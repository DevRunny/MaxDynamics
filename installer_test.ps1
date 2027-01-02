# Run in Windows PowerShell or pwsh. Pass -UseBuild to test the built ASI and
# the pinned Win32 loader. All game directories are disposable fixtures.
param([switch]$UseBuild)

$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot ('build\installer-test-' + [guid]::NewGuid().ToString('N'))
$installer = Join-Path $root 'installer.ps1'
$source = Join-Path $root 'MaxDynamics.asi'
$bundled = Join-Path $root 'build\asi\dinput.dll'
$oldProxy = Join-Path $root 'old.dll'
$otherLoader = Join-Path $root 'other-loader.dll'

function New-TestLibrary([string]$Product, [string]$Target, [string]$Machine = 'x86') {
    $id = 'Test' + [guid]::NewGuid().ToString('N')
    $code = '[assembly: System.Reflection.AssemblyProduct("' + $Product + '")] public class ' + $id + ' {}'
    # pwsh Add-Type omits the native version resource. Use the Windows compiler.
    [IO.File]::WriteAllText("$Target.cs", $code)
    & "$env:WINDIR\Microsoft.NET\Framework\v4.0.30319\csc.exe" /nologo /target:library "/platform:$Machine" "/out:$Target" "$Target.cs"
    if ($LASTEXITCODE) { throw "Cannot create test fixture $Target." }
}

function Add-TestExport([string]$Path) {
    # Give the fixture a single named export in the first section. It only
    # needs a readable PE table and version resource. No test DLL is executed.
    $image = [IO.File]::ReadAllBytes($Path)
    $pe = [BitConverter]::ToInt32($image, 60)
    $first = $pe + 24 + [BitConverter]::ToUInt16($image, $pe + 20)
    $rva = [BitConverter]::ToInt32($image, $first + 12)
    $raw = [BitConverter]::ToInt32($image, $first + 20)
    [Array]::Clear($image, $raw, 80)
    [BitConverter]::GetBytes($rva).CopyTo($image, $pe + 120)
    [BitConverter]::GetBytes(80).CopyTo($image, $pe + 124)
    $image[$raw + 20] = $image[$raw + 24] = 1
    [BitConverter]::GetBytes($rva + 40).CopyTo($image, $raw + 28)
    [BitConverter]::GetBytes($rva + 44).CopyTo($image, $raw + 32)
    [BitConverter]::GetBytes($rva + 48).CopyTo($image, $raw + 36)
    [BitConverter]::GetBytes($rva + 80).CopyTo($image, $raw + 40)
    [BitConverter]::GetBytes($rva + 52).CopyTo($image, $raw + 44)
    [Text.Encoding]::ASCII.GetBytes('Direct3DCreate8').CopyTo($image, $raw + 52)
    [IO.File]::WriteAllBytes($Path, $image)
}

function Assert-Installer([bool]$Passed, [string]$What) {
    if (-not $Passed) { throw "Failed $What in $game" }
}

function Get-TestHash([string]$Path) { (Get-FileHash -LiteralPath $Path).Hash }

function New-TestGame([string]$Label) {
    $script:game = Join-Path $root $Label
    [void][IO.Directory]::CreateDirectory($game)
    $script:proxy = Join-Path $game 'd3d8.dll'
    $script:dinputDll = Join-Path $game 'dinput.dll'
    $script:exe = Join-Path $game 'maxpayne.exe'
    $script:asi = Join-Path $game 'scripts\MaxDynamics.asi'
    $script:ini = Join-Path $game 'MaxDynamics.ini'
    $script:backup = Join-Path $game 'd3d8.MaxDynamics-backup.dll'
    # Include the flag and marker that older installers changed on uninstall.
    $header = [byte[]]::new(96)
    $header[0], $header[1], $header[60] = 0x4D, 0x5A, 64
    $header[64], $header[65], $header[86] = 0x50, 0x45, 0x20
    [IO.File]::WriteAllBytes($exe, $header)
    [IO.File]::AppendAllText($exe, 'X_Character rlmfc.dll')
    $script:exeHash = Get-TestHash $exe
    [IO.File]::WriteAllText((Join-Path $game 'MaxDynamics.laa'), 'legacy')
    [IO.File]::WriteAllText($ini, 'my settings')
}

function Invoke-TestInstall([string]$Action, [int]$Expected = 0) {
    $messages = & $installer -Action $Action -GameDir $game -Quiet 6>&1
    Assert-Installer ($LASTEXITCODE -eq $Expected) "$Action exit $LASTEXITCODE (expected $Expected) $messages"
    Assert-Installer ((Get-TestHash $exe) -eq $exeHash) 'unchanged EXE'
    Assert-Installer (Test-Path -LiteralPath (Join-Path $game 'MaxDynamics.laa')) 'unchanged EXE marker'
    Assert-Installer ([IO.File]::ReadAllText($ini) -ceq 'my settings') 'unchanged INI'
    if ($Expected -eq 0) {
        if ($Action -eq 'Install') { Assert-Installer ((Get-TestHash $asi) -eq (Get-TestHash $source)) 'plugin' }
        else { Assert-Installer (-not (Test-Path -LiteralPath $asi)) 'no plugin after uninstall' }
    }
}

try {
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $bundled))
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'installer.ps1') -Destination $installer
    New-TestLibrary 'MaxDynamics' $oldProxy
    New-TestLibrary 'Ultimate-ASI-Loader-x86' $otherLoader
    Add-TestExport $otherLoader
    $dxvk = Join-Path $root 'dxvk.dll'
    New-TestLibrary 'DXVK' $dxvk
    Add-TestExport $dxvk
    $fetch = Join-Path $root 'fetch-asi.ps1'
    if ($UseBuild) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'MaxDynamics.asi') -Destination $source
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'build\asi\dinput.dll') -Destination $bundled
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'fetch-asi.ps1') -Destination $fetch
    } else {
        # Keep tests offline, even for a first install with an empty cache.
        New-TestLibrary 'MaxDynamics' $source
        New-TestLibrary 'Ultimate-ASI-Loader' (Join-Path $root 'loader.dll')
        [IO.File]::WriteAllText($fetch, 'Copy-Item -LiteralPath (Join-Path $PSScriptRoot "loader.dll") -Destination (Join-Path $PSScriptRoot "build\asi\dinput.dll")')
    }

    New-TestGame 'vanilla'
    Invoke-TestInstall Install
    Assert-Installer ((Get-TestHash $dinputDll) -eq (Get-TestHash $bundled)) 'bundled loader'
    [IO.File]::AppendAllText($asi, 'old build')
    Invoke-TestInstall Install
    [IO.File]::WriteAllText((Join-Path $game 'scripts\Another.asi'), 'another mod')
    Invoke-TestInstall Uninstall
    Assert-Installer ((Get-TestHash $dinputDll) -eq (Get-TestHash $bundled)) 'retain shared loader'
    Assert-Installer (-not (Test-Path -LiteralPath $proxy)) 'no graphics shim'

    foreach ($name in 'd3d8.MaxDynamics-backup.dll', 'd3d8.MaxRagdolls-backup.dll', 'd3d8.ragdolls-backup.dll') {
        New-TestGame "upgrade $name"
        Copy-Item -LiteralPath $oldProxy -Destination $proxy
        Copy-Item -LiteralPath $otherLoader -Destination $dinputDll
        $saved = Join-Path $game $name
        Copy-Item -LiteralPath $dxvk -Destination $saved
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $asi))
        $wide = Join-Path $game 'scripts\MaxPayne.WidescreenFix.asi'
        [IO.File]::WriteAllText($wide, 'widescreen')
        Invoke-TestInstall Install
        Invoke-TestInstall Uninstall
        Assert-Installer ((Get-TestHash $proxy) -eq (Get-TestHash $saved)) 'restore graphics wrapper'
        Assert-Installer ((Get-TestHash $otherLoader) -eq (Get-TestHash $dinputDll)) 'preserve FixPack loader'
        Assert-Installer ([IO.File]::ReadAllText($wide) -eq 'widescreen') 'preserve widescreen'
        $kept = Get-ChildItem -LiteralPath $game -Directory -Filter 'MaxDynamics-before-ASI-*'
        Assert-Installer ((Get-TestHash (Join-Path $kept.FullName 'd3d8.dll')) -eq (Get-TestHash $oldProxy)) 'retired old DLL'
    }

    New-TestGame 'unrecognized backups'
    Copy-Item -LiteralPath $oldProxy -Destination $proxy
    New-TestLibrary 'ReShade' $backup
    Add-TestExport $backup
    $hashBefore = Get-TestHash $backup
    New-TestLibrary 'dgVoodoo' (Join-Path $game 'd3d8.MaxRagdolls-backup.dll')
    Invoke-TestInstall Install
    Assert-Installer (-not (Test-Path -LiteralPath $proxy)) 'reject generic ReShade or DLL without D3D8 export'
    Assert-Installer ((Get-TestHash $backup) -eq $hashBefore) 'keep unrecognized backup'

    New-TestGame 'no wrapper'
    Copy-Item -LiteralPath $oldProxy -Destination $proxy
    Invoke-TestInstall Install
    Assert-Installer (-not (Test-Path -LiteralPath $proxy)) 'old proxy no longer active'

    New-TestGame 'other wrapper'
    [IO.File]::WriteAllText($proxy, 'foreign d3d8')
    [IO.File]::WriteAllText($backup, 'old backup')
    Copy-Item -LiteralPath $otherLoader -Destination (Join-Path $game 'dinput-old.dll')
    Invoke-TestInstall Install
    Assert-Installer ((Get-TestHash $dinputDll) -eq (Get-TestHash $bundled)) 'ignore inactive loader'
    Invoke-TestInstall Uninstall
    Assert-Installer ([IO.File]::ReadAllText($proxy) -ceq 'foreign d3d8') 'untouched d3d8'
    Assert-Installer ([IO.File]::ReadAllText($backup) -ceq 'old backup') 'untouched backup'

    New-TestGame 'loader under restored name'
    Copy-Item -LiteralPath $oldProxy -Destination $proxy
    [IO.File]::WriteAllText($backup, 'unsupported wrapper')
    $restored = if ($UseBuild) { $bundled } else { $otherLoader }
    Copy-Item -LiteralPath $restored -Destination (Join-Path $game 'd3d8.ragdolls-backup.dll')
    Invoke-TestInstall Install
    Assert-Installer ((Get-TestHash $proxy) -eq (Get-TestHash $restored)) 'restore alternate ASI loader'
    Assert-Installer (-not (Test-Path -LiteralPath $dinputDll)) 'no second loader'

    New-TestGame 'avoid duplicate loader on upgrade'
    Copy-Item -LiteralPath $oldProxy -Destination $proxy
    Copy-Item -LiteralPath $restored -Destination $backup
    Copy-Item -LiteralPath $otherLoader -Destination $dinputDll
    Invoke-TestInstall Install
    Assert-Installer (-not (Test-Path -LiteralPath $proxy)) 'avoid activating a second loader'
    Assert-Installer ((Get-TestHash $backup) -eq (Get-TestHash $restored)) 'retain inactive loader backup'

    New-TestGame 'input conflict'
    [IO.File]::WriteAllText($dinputDll, 'foreign dinput')
    Copy-Item -LiteralPath $oldProxy -Destination $proxy
    Invoke-TestInstall Install 1
    Assert-Installer (-not (Test-Path -LiteralPath $asi)) 'skip incomplete install'
    Assert-Installer ((Get-TestHash $proxy) -eq (Get-TestHash $oldProxy)) 'old mod still active'
    Copy-Item -LiteralPath $otherLoader -Destination (Join-Path $game 'winmm.dll')
    Invoke-TestInstall Install
    Invoke-TestInstall Uninstall
    Assert-Installer ([IO.File]::ReadAllText($dinputDll) -ceq 'foreign dinput') 'preserve foreign input'

    New-TestGame 'wrong architecture'
    New-TestLibrary 'Ultimate-ASI-Loader' $dinputDll 'x64'
    $before = Get-TestHash $dinputDll
    Invoke-TestInstall Install 1
    Assert-Installer ((Get-TestHash $dinputDll) -eq $before) 'preserve incompatible loader'
    Assert-Installer (-not (Test-Path -LiteralPath $asi)) 'refuse incompatible loader'

    New-TestGame 'plugin conflict'
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $asi))
    [IO.File]::WriteAllText($asi, 'unknown')
    Invoke-TestInstall Install 1
    Invoke-TestInstall Uninstall 1
    Assert-Installer ([IO.File]::ReadAllText($asi) -ceq 'unknown') 'preserve unknown plugin'
    Assert-Installer (-not (Test-Path -LiteralPath $dinputDll)) 'no partial install'

    New-TestGame 'rollback'
    Copy-Item -LiteralPath $oldProxy -Destination $proxy
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $asi))
    Copy-Item -LiteralPath $oldProxy -Destination $asi
    $locked = [IO.File]::OpenRead($proxy)
    try { Invoke-TestInstall Install 1 } finally { $locked.Dispose() }
    Assert-Installer ((Get-TestHash $asi) -eq (Get-TestHash $oldProxy)) 'prior ASI after rollback'
    Assert-Installer (-not (Test-Path -LiteralPath $dinputDll)) 'revert new loader'
    Assert-Installer ((Get-TestHash $proxy) -eq (Get-TestHash $oldProxy)) 'locked prior proxy'

    New-TestGame 'offline'
    [IO.File]::WriteAllText($fetch, 'throw "offline"')
    Invoke-TestInstall Install 1
    Assert-Installer (-not (Test-Path -LiteralPath $asi)) 'refuse unverified loader'
    Copy-Item -LiteralPath $otherLoader -Destination $dinputDll
    Invoke-TestInstall Install
    Assert-Installer ((Get-TestHash $dinputDll) -eq (Get-TestHash $otherLoader)) 'no fetch with loader'
    Write-Output 'MaxDynamics ASI installation, upgrades, coexistence and rollback passed.'
} finally {
    $testRoot = [IO.Path]::GetFullPath($root)
    $allowed = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot 'build'))
    if ((Split-Path -Parent $testRoot) -eq $allowed -and (Split-Path -Leaf $testRoot) -match '^installer-test-[0-9a-f]{32}$' -and
        (Test-Path -LiteralPath $testRoot -PathType Container)) {
        Remove-Item -LiteralPath $testRoot -Recurse -Force
    }
}
