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
    $product = (Get-Item -LiteralPath $Path -Force).VersionInfo.ProductName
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

# Earlier builds let maxpayne.exe use more than 2 GB and left a mark to say so.
# The installer no longer does it: the Steam executable, as shipped, answers a
# changed header with "Steam Error".
function Clear-LargeAddress([string]$GameDir) {
    $marks = @('MaxDynamics.laa', 'MaxRagdolls.laa', 'ragdolls.laa') | ForEach-Object { Join-Path $GameDir $_ } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf }
    $exe = Join-Path $GameDir 'maxpayne.exe'
    if (-not $marks) { return }
    if (-not (Test-GameExe $exe)) { return }
    $bytes = [System.IO.File]::ReadAllBytes($exe)
    if ($bytes.Length -lt 64 -or [BitConverter]::ToUInt16($bytes, 0) -ne 0x5A4D) { return }
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    if ($pe -lt 64 -or $pe -gt $bytes.Length - 24 -or [BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550) { return }
    $chars = [BitConverter]::ToUInt16($bytes, $pe + 22)
    if ($chars -band 0x20) {
        $bytes[$pe + 22] = [byte]($chars -band 0xDF)
        [System.IO.File]::WriteAllBytes($exe, $bytes)
        Write-Host 'The large-address flag has been removed from maxpayne.exe.'
    }
    $marks | ForEach-Object { Remove-Item -LiteralPath $_ -Force }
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
$dest = Join-Path $GameDir 'd3d8.dll'
# Keep the proxy's search order. A previous installation can still be using
# either old name. Preserve these files in place during an upgrade.
$backupNames = @('d3d8.MaxDynamics-backup.dll', 'd3d8.MaxRagdolls-backup.dll', 'd3d8.ragdolls-backup.dll')
$exists = Test-Path -LiteralPath $dest
if ($exists) {
    $item = Get-Item -LiteralPath $dest -Force
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Show-Note "Cannot replace a directory or link at `"$dest`". Nothing has been changed." 'Error'
        exit 1
    }
}

if ($Action -eq 'Uninstall') {
    if (Test-OurDll $dest) {
        $backup = $backupNames | ForEach-Object { Join-Path $GameDir $_ } |
            Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
        if ($backup) {
            if ((Get-Item -LiteralPath $backup -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
                Show-Note "The backup is a link. Restore it manually from `"$backup`". Nothing has been changed." 'Error'
                exit 1
            }
            Move-Item -LiteralPath $backup -Destination $dest -Force
            Write-Host 'The previous d3d8.dll has been restored.'
        } else {
            Remove-Item -LiteralPath $dest -Force
            Write-Host 'The d3d8.dll of this mod has been removed.'
        }
    } else {
        Write-Host 'The game folder has no d3d8.dll of this mod.'
    }
    Clear-LargeAddress $GameDir
    Show-Note "MaxDynamics has been removed.`n$GameDir" 'Information'
    exit 0
}

$dll = Join-Path $Root 'd3d8.dll'
if (-not (Test-OurDll $dll)) {
    Show-Note 'There is no built d3d8.dll in the mod folder. Run build.cmd first.' 'Error'
    exit 1
}
$exe = Join-Path $GameDir 'maxpayne.exe'
if (-not (Test-GameExe $exe)) {
    Show-Note "This maxpayne.exe does not look like Max Payne 1.05.`nNothing has been changed." 'Error'
    exit 1
}

if ($exists -and -not (Test-OurDll $dest)) {
    $backup = Join-Path $GameDir $backupNames[0]
    if (Test-Path -LiteralPath $backup) {
        $item = Get-Item -LiteralPath $backup -Force
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            (Get-FileHash -LiteralPath $dest).Hash -ne (Get-FileHash -LiteralPath $backup).Hash) {
            Show-Note "The existing d3d8.dll differs from $($backupNames[0]) or the backup path is in use.`nKeep both files safe and free the backup path before installing MaxDynamics. Nothing has been changed." 'Error'
            exit 1
        }
    } else {
        [IO.File]::Copy($dest, $backup, $false)
        Write-Host "The previous d3d8.dll is saved as $($backupNames[0])."
    }
}
# Stage on the same volume. Replacing the directory entry also preserves
# wrappers installed as hard links to a shared DLL.
if ($dll -ne $dest) {
    $stage = Join-Path $GameDir ([IO.Path]::GetRandomFileName())
    [IO.File]::Copy($dll, $stage, $false)
    try {
        if ($exists) {
            [IO.File]::Replace($stage, $dest, [NullString]::Value)
        } else {
            [IO.File]::Move($stage, $dest)
        }
    } finally {
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Force }
    }
}
Show-Note "MaxDynamics has been installed.`n$GameDir`n`nIf the game is running, close it and start it again." 'Information'
exit 0
