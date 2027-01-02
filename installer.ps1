param(
    [ValidateSet('Install', 'Uninstall')]
    [string]$Action = 'Install',
    [string]$GameDir = '',
    [switch]$Quiet
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$Root = $PSScriptRoot

if (-not $Quiet) {
    Add-Type -AssemblyName System.Windows.Forms
    [System.Windows.Forms.Application]::EnableVisualStyles()
}

function Show-Note([string]$Text, [string]$Icon) {
    Write-Host $Text
    if ($Quiet) { return }
    [void][System.Windows.Forms.MessageBox]::Show(
        $Text,
        'MaxDynamics',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        $Icon
    )
}

function Test-OurDll([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
    $product = [Diagnostics.FileVersionInfo]::GetVersionInfo($Path).ProductName
    if ($product) { return $product -in @('MaxDynamics', 'MaxRagdolls') }
    # Builds from before the file said what it is carry this mark instead.
    $text = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($Path))
    return $text.Contains('MaxRagdolls-1')
}

function Test-GameExe([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    $text = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($Path))
    return $text.Contains('X_Character') -and $text.Contains('rlmfc.dll')
}

function Find-SteamGame {
    $roots = New-Object System.Collections.Generic.List[string]
    foreach ($reg in @(
        'HKCU:\Software\Valve\Steam',
        'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam',
        'HKLM:\SOFTWARE\Valve\Steam'
    )) {
        $item = Get-ItemProperty -Path $reg -ErrorAction SilentlyContinue
        if ($item -and $item.SteamPath) { $roots.Add($item.SteamPath) }
    }
    foreach ($root in ($roots | Select-Object -Unique)) {
        $libs = New-Object System.Collections.Generic.List[string]
        $libs.Add($root)
        $vdf = Join-Path $root 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            foreach ($line in [System.IO.File]::ReadAllLines($vdf)) {
                if ($line -match '"path"\s+"([^"]+)"') {
                    $libs.Add(($Matches[1] -replace '\\\\', '\'))
                }
            }
        }
        foreach ($lib in ($libs | Select-Object -Unique)) {
            $manifest = Join-Path $lib 'steamapps\appmanifest_12140.acf'
            if (-not (Test-Path -LiteralPath $manifest)) { continue }
            $install = ''
            foreach ($line in [System.IO.File]::ReadAllLines($manifest)) {
                if ($line -match '"installdir"\s+"([^"]+)"') { $install = $Matches[1] }
            }
            if (-not $install) { continue }
            $dir = Join-Path (Join-Path $lib 'steamapps\common') $install
            if (Test-Path -LiteralPath (Join-Path $dir 'maxpayne.exe')) { return $dir }
        }
    }
    return ''
}

function Resolve-GameDir([string]$Path) {
    if (-not $Path) { return '' }
    if (Test-Path -LiteralPath (Join-Path $Path 'maxpayne.exe')) { return $Path }
    $child = Get-ChildItem -LiteralPath $Path -Directory -ErrorAction SilentlyContinue |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'maxpayne.exe') } |
        Select-Object -First 1
    if ($child) { return $child.FullName }
    return ''
}

function Select-GameFolder([string]$Initial, [string]$Title) {
    while ($true) {
        $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
        $dialog.Description = $Title
        $dialog.ShowNewFolderButton = $false
        if ($Initial -and (Test-Path -LiteralPath $Initial)) {
            $dialog.SelectedPath = $Initial
        }
        if ($dialog.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) { return '' }
        $resolved = Resolve-GameDir $dialog.SelectedPath
        if ($resolved) { return $resolved }
        [void][System.Windows.Forms.MessageBox]::Show(
            "There is no maxpayne.exe in this folder.`nChoose the game folder.",
            'MaxDynamics',
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning
        )
    }
}

# Inspect the PE file on disk. Loading a DLL to check its exports would run
# the mod's initialization code in the installer.
function Test-X86Dll([string]$Path, [string]$Export) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 64 -or [BitConverter]::ToUInt16($bytes, 0) -ne 0x5A4D) { return $false }
    $pe = [BitConverter]::ToInt32($bytes, 60)
    if ($pe -lt 64 -or $pe -gt $bytes.Length - 26 -or
        [BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550 -or
        [BitConverter]::ToUInt16($bytes, $pe + 4) -ne 0x14C -or
        -not ([BitConverter]::ToUInt16($bytes, $pe + 22) -band 0x2000) -or
        [BitConverter]::ToUInt16($bytes, $pe + 24) -ne 0x10B) { return $false }
    if (-not $Export) { return $true }

    $count = [BitConverter]::ToUInt16($bytes, $pe + 6)
    $optional = [BitConverter]::ToUInt16($bytes, $pe + 20)
    $table = $pe + 24 + $optional
    if ($optional -lt 104 -or $count -gt 96 -or $table + 40 * $count -gt $bytes.Length) { return $false }
    function Get-RawOffset([long]$Rva, [int]$Length) {
        for ($i = 0; $i -lt $count; $i++) {
            $section = $table + $i * 40
            $delta = $Rva - [BitConverter]::ToUInt32($bytes, $section + 12)
            if ($delta -lt 0 -or $delta + $Length -gt [BitConverter]::ToUInt32($bytes, $section + 16)) { continue }
            $offset = $delta + [BitConverter]::ToUInt32($bytes, $section + 20)
            if ($offset + $Length -le $bytes.Length) { return $offset }
        }
        return -1
    }

    if (-not [BitConverter]::ToUInt32($bytes, $pe + 116) -or [BitConverter]::ToUInt32($bytes, $pe + 124) -lt 40) { return $false }
    $directory = Get-RawOffset ([BitConverter]::ToUInt32($bytes, $pe + 120)) 40
    if ($directory -lt 0) { return $false }
    $functions = [BitConverter]::ToUInt32($bytes, $directory + 20)
    $names = [BitConverter]::ToUInt32($bytes, $directory + 24)
    if (-not $names -or $names -gt 65535 -or -not $functions -or $functions -gt 65536) { return $false }
    $addresses = Get-RawOffset ([BitConverter]::ToUInt32($bytes, $directory + 28)) ($functions * 4)
    $list = Get-RawOffset ([BitConverter]::ToUInt32($bytes, $directory + 32)) ($names * 4)
    $ordinals = Get-RawOffset ([BitConverter]::ToUInt32($bytes, $directory + 36)) ($names * 2)
    if ($addresses -lt 0 -or $list -lt 0 -or $ordinals -lt 0) { return $false }
    for ($index = 0; $index -lt $names; $index++) {
        $name = Get-RawOffset ([BitConverter]::ToUInt32($bytes, $list + 4 * $index)) ($Export.Length + 1)
        if ($name -ge 0 -and $bytes[$name + $Export.Length] -eq 0 -and
            [Text.Encoding]::ASCII.GetString($bytes, $name, $Export.Length) -ceq $Export) {
            $ordinal = [BitConverter]::ToUInt16($bytes, $ordinals + 2 * $index)
            if ($ordinal -ge $functions) { return $false }
            return (Get-RawOffset ([BitConverter]::ToUInt32($bytes, $addresses + 4 * $ordinal)) 1) -ge 0
        }
    }
    return $false
}

function Test-LoaderName($Info) {
    return $Info.ProductName -match '^Ultimate[- ]ASI[- ]Loader(?:-x86)?$' -or
        $Info.FileDescription -eq 'Ultimate ASI Loader'
}

function Test-UltimateLoader([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
    return (Test-LoaderName ([Diagnostics.FileVersionInfo]::GetVersionInfo($Path))) -and (Test-X86Dll $Path)
}

function Test-GraphicsWrapper([string]$Path) {
    # Match the previous proxy's allowlist. Other ReShade files use the same
    # product name as crosire's D3D8to9.
    $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($Path)
    $known = $info.ProductName -match 'dgVoodoo|DXVK' -or $info.FileDescription -match 'dgVoodoo|DXVK' -or
        ($info.ProductName -eq 'ReShade' -and $info.FileDescription -eq 'd3d8to9' -and
         $info.CompanyName -eq 'crosire' -and $info.OriginalFilename -eq 'd3d8.dll') -or (Test-LoaderName $info)
    return $known -and (Test-X86Dll $Path 'Direct3DCreate8')
}

function Assert-RegularPath([string]$Path, [bool]$Directory = $false) {
    $item = Get-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    if ($item -and ($item.PSIsContainer -ne $Directory -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint))) {
        throw "Cannot update a link or unexpected file type at $Path."
    }
}

function Find-Loader([string]$Dir, [string]$RestoredProxy) {
    # Only the loader's supported proxy names count. A saved copy may have
    # the same product name (e.g. dinput-old.dll or d3d8.*-backup.dll).
    $names = @(
        'dinput', 'dinput8', 'dsound', 'winmm', 'version', 'ddraw', 'msacm32', 'msvfw32',
        'd3d8', 'd3d9', 'd3d10', 'd3d11', 'd3d12', 'dxgi', 'wininet', 'winhttp', 'xlive',
        'binkw32', 'bink2w32', 'vorbisFile', 'xinput1_1', 'xinput1_2', 'xinput1_3',
        'xinput1_4', 'xinput9_1_0', 'xinputuap'
    )
    foreach ($dll in Get-ChildItem -LiteralPath $Dir -File -Filter '*.dll' -Force) {
        if ($dll.BaseName -notin $names) { continue }
        if (Test-UltimateLoader $dll.FullName) { return $dll.Name }
    }
    if ($RestoredProxy -and (Test-UltimateLoader $RestoredProxy)) { return 'd3d8.dll' }
}

function Find-GraphicsBackup([string]$Dir) {
    foreach ($name in 'd3d8.MaxDynamics-backup.dll', 'd3d8.MaxRagdolls-backup.dll', 'd3d8.ragdolls-backup.dll') {
        $file = Join-Path $Dir $name
        Assert-RegularPath $file
        if (-not (Test-Path -LiteralPath $file)) { continue }
        if (Test-GraphicsWrapper $file) {
            if ((Test-UltimateLoader $file) -and (Find-Loader $Dir)) {
                Write-Host "Keeping $name as a backup because an ASI loader is already installed."
                continue
            }
            return $file
        }
        Show-Note "Left $name in place. It could not be verified as a supported 32-bit D3D8 wrapper." 'Warning'
    }
}

# Stage next to the game. Replacing a directory entry preserves hard-linked
# files. Keep the previous ASI until the graphics wrapper is back in place.
function Set-GameFile([string]$Target, [string]$Source, [string]$Keep) {
    $old = $null
    if (Test-Path -LiteralPath $Target) {
        Assert-RegularPath $Target
        if ($Target -eq $inputDll -or -not (Test-OurDll $Target)) {
            throw "Another file now exists at $Target. Please check the game folder."
        }
        $old = if ($Keep) { $Keep } else { Join-Path $GameDir ([IO.Path]::GetRandomFileName()) }
    }
    if ($Source) {
        $temp = Join-Path $GameDir ([IO.Path]::GetRandomFileName())
        [IO.File]::Copy($Source, $temp, $false)
        try {
            if ($old) { [IO.File]::Replace($temp, $Target, $old) }
            else { [IO.File]::Move($temp, $Target) }
        } finally {
            if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Force }
        }
    } else {
        [IO.File]::Move($Target, $old)
    }
    $changes.Push(@{ Target = $Target; Old = $old; Keep = $Keep })
}

if (-not $GameDir -and -not $Quiet) {
    $prompt = if ($Action -eq 'Uninstall') {
        'Choose the Max Payne folder to remove MaxDynamics from'
    } else {
        'Choose the Max Payne folder (the one with maxpayne.exe)'
    }
    $GameDir = Select-GameFolder (Find-SteamGame) $prompt
}
$GameDir = Resolve-GameDir $GameDir
if (-not $GameDir) {
    Show-Note 'No game folder was chosen.' 'Information'
    exit 1
}
$GameDir = (Get-Item -LiteralPath $GameDir).FullName
$scripts = Join-Path $GameDir 'scripts'
$plugin = Join-Path $scripts 'MaxDynamics.asi'
$proxy = Join-Path $GameDir 'd3d8.dll'
$inputDll = Join-Path $GameDir 'dinput.dll'
$install = $Action -eq 'Install'
$changes = [Collections.Stack]::new()

try {
    Assert-RegularPath $scripts $true
    Assert-RegularPath $plugin
    $hasPlugin = Test-Path -LiteralPath $plugin
    if ($hasPlugin -and -not (Test-OurDll $plugin)) {
        throw "Another file already uses $plugin. Move it somewhere safe first."
    }
    $legacy = Test-OurDll $proxy
    $wrapper = $null
    if ($legacy) {
        Assert-RegularPath $proxy
        $wrapper = Find-GraphicsBackup $GameDir
    }
    if ($install) {
        $source = Join-Path $Root 'MaxDynamics.asi'
        if (-not (Test-OurDll $source) -or -not (Test-X86Dll $source)) {
            throw 'Run build.cmd to build a 32-bit MaxDynamics.asi first.'
        }
        if (-not (Test-GameExe (Join-Path $GameDir 'maxpayne.exe'))) {
            throw 'The selected executable does not look like Max Payne 1.05.'
        }
        foreach ($other in 'MaxDynamics.asi', 'plugins\MaxDynamics.asi', 'update\MaxDynamics.asi') {
            if (Test-Path -LiteralPath (Join-Path $GameDir $other)) {
                throw "Another copy exists at $other. Keep only scripts\MaxDynamics.asi before installing."
            }
        }
        $loader = Find-Loader $GameDir $wrapper
        if ($loader) {
            Write-Host "Keeping the existing Ultimate ASI Loader ($loader)."
        } else {
            Assert-RegularPath $inputDll
            if (Test-Path -LiteralPath $inputDll) {
                throw 'Another dinput.dll is installed. Keep it in place. Set up a compatible 32-bit ASI loader first, then copy MaxDynamics.asi into scripts.'
            }
            $bundled = Join-Path $Root 'build\asi\dinput.dll'
            # Also check the pinned SHA256 when using a cached download.
            & (Join-Path $Root 'fetch-asi.ps1')
            if (-not (Test-UltimateLoader $bundled)) { throw 'A 32-bit Ultimate ASI Loader is required.' }
            Set-GameFile $inputDll $bundled
        }
        [void][IO.Directory]::CreateDirectory($scripts)
        Set-GameFile $plugin $source
    } elseif ($hasPlugin) {
        Set-GameFile $plugin
    }

    if ($legacy) {
        $backupDir = Join-Path $GameDir ('MaxDynamics-before-ASI-' + (Get-Date -Format 'yyyyMMdd-HHmmssfff'))
        New-Item -ItemType Directory -Path $backupDir | Out-Null
        Set-GameFile $proxy $wrapper (Join-Path $backupDir 'd3d8.dll')
        Write-Host "The previous MaxDynamics DLL is in $backupDir."
        if ($wrapper) { Write-Host "Restored d3d8.dll from $wrapper." }
    }
} catch {
    $reason = $_.Exception.Message
    while ($changes.Count) {
        $change = $changes.Pop()
        if (-not $change.Old) { Remove-Item -LiteralPath $change.Target -Force }
        elseif (Test-Path -LiteralPath $change.Target) {
            [IO.File]::Replace($change.Old, $change.Target, [NullString]::Value)
        } else {
            [IO.File]::Move($change.Old, $change.Target)
        }
    }
    Show-Note $reason 'Error'
    exit 1
}
foreach ($change in $changes) {
    if ($change.Old -and -not $change.Keep) { Remove-Item -LiteralPath $change.Old -Force }
}
if ($install) {
    Show-Note "MaxDynamics has been installed in $scripts. Restart the game to use it." 'Information'
} else {
    # Other plugins may now depend on the loader, even if we installed it.
    Show-Note 'MaxDynamics has been removed. The ASI loader and your settings are unchanged.' 'Information'
}
exit 0
