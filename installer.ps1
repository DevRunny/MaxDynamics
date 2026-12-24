param(
    [ValidateSet('Install', 'Uninstall')]
    [string]$Action = 'Install',
    [string]$GameDir = '',
    [switch]$Quiet
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$Root = $PSScriptRoot

Add-Type -AssemblyName System.Windows.Forms
[System.Windows.Forms.Application]::EnableVisualStyles()

function Show-Note([string]$Text, [string]$Icon) {
    Write-Host $Text
    if ($Quiet) { return }
    [void][System.Windows.Forms.MessageBox]::Show(
        $Text,
        'MaxRagdolls',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        $Icon
    )
}

function Test-OurDll([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    if ((Get-Item -LiteralPath $Path).VersionInfo.ProductName -eq 'MaxRagdolls') { return $true }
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
            'MaxRagdolls',
            [System.Windows.Forms.MessageBoxButtons]::OK,
            [System.Windows.Forms.MessageBoxIcon]::Warning
        )
    }
}

# Earlier builds let maxpayne.exe use more than 2 GB and left a mark to say so.
# The installer no longer does it: the Steam executable, as shipped, answers a
# changed header with "Steam Error".
function Clear-LargeAddress([string]$GameDir) {
    # The mark was once named ragdolls.laa.
    $marks = @('MaxRagdolls.laa', 'ragdolls.laa') | ForEach-Object { Join-Path $GameDir $_ } |
        Where-Object { Test-Path -LiteralPath $_ }
    $exe = Join-Path $GameDir 'maxpayne.exe'
    if (-not $marks) { return }
    if (-not (Test-Path -LiteralPath $exe)) { return }
    $bytes = [System.IO.File]::ReadAllBytes($exe)
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    $chars = [BitConverter]::ToUInt16($bytes, $pe + 22)
    $chars = $chars -band (-bnot 0x20)
    $bytes[$pe + 22] = [byte]($chars -band 0xFF)
    $bytes[$pe + 23] = [byte](($chars -shr 8) -band 0xFF)
    [System.IO.File]::WriteAllBytes($exe, $bytes)
    $marks | ForEach-Object { Remove-Item -LiteralPath $_ -Force }
    Write-Host 'The large-address flag has been removed from maxpayne.exe.'
}

$initial = Find-SteamGame
if (-not $GameDir) {
    $prompt = if ($Action -eq 'Uninstall') {
        'Choose the Max Payne folder to remove MaxRagdolls from'
    } else {
        'Choose the Max Payne folder (the one with maxpayne.exe)'
    }
    $GameDir = Select-GameFolder $initial $prompt
}
$GameDir = Resolve-GameDir $GameDir
if (-not $GameDir) {
    Show-Note 'No game folder was chosen.' ([System.Windows.Forms.MessageBoxIcon]::Information)
    exit 1
}

if ($Action -eq 'Uninstall') {
    $dest = Join-Path $GameDir 'd3d8.dll'
    $backup = Join-Path $GameDir 'd3d8.MaxRagdolls-backup.dll'
    if (-not (Test-Path -LiteralPath $backup)) {
        $backup = Join-Path $GameDir 'd3d8.ragdolls-backup.dll'
    }
    if (Test-OurDll $dest) {
        if (Test-Path -LiteralPath $backup) {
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
    Show-Note "MaxRagdolls has been removed.`n$GameDir" ([System.Windows.Forms.MessageBoxIcon]::Information)
    exit 0
}

$dll = Join-Path $Root 'd3d8.dll'
if (-not (Test-OurDll $dll)) {
    Show-Note 'There is no built d3d8.dll in the mod folder. Run build.cmd first.' ([System.Windows.Forms.MessageBoxIcon]::Error)
    exit 1
}
$exe = Join-Path $GameDir 'maxpayne.exe'
if (-not (Test-GameExe $exe)) {
    Show-Note "This maxpayne.exe does not look like Max Payne 1.05.`nNothing has been changed." ([System.Windows.Forms.MessageBoxIcon]::Error)
    exit 1
}

$dest = Join-Path $GameDir 'd3d8.dll'
$backup = Join-Path $GameDir 'd3d8.MaxRagdolls-backup.dll'
$older = Join-Path $GameDir 'd3d8.ragdolls-backup.dll'
if ((Test-Path -LiteralPath $dest) -and -not (Test-OurDll $dest) -and -not (Test-Path -LiteralPath $backup) `
        -and -not (Test-Path -LiteralPath $older)) {
    Copy-Item -LiteralPath $dest -Destination $backup -Force
    Write-Host 'The previous d3d8.dll is saved as d3d8.MaxRagdolls-backup.dll.'
}
Copy-Item -LiteralPath $dll -Destination $dest -Force
Show-Note "MaxRagdolls has been installed.`n$GameDir`n`nIf the game is running, close it and start it again." ([System.Windows.Forms.MessageBoxIcon]::Information)
exit 0
