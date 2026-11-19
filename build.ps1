# Builds this SMLoader mod.
#
#   .\build.ps1                      build into .\build
#   .\build.ps1 -Install             build and install into the game (game must be closed)
#   .\build.ps1 -Package             build and create the release zip in .\dist
#   .\build.ps1 -GameDir "D:\Games\Steam\steamapps\common\Scrap Mechanic" -Install
#
# Needs Visual Studio 2022/2026 (or Build Tools) with "Desktop development with C++".
# The game needs SMLoader (https://github.com/CazymirTM/SMLoader) installed.
param(
    [switch]$Install,
    [switch]$Package,
    [string]$GameDir
)
$ErrorActionPreference = 'Stop'
$ModName = Split-Path $PSScriptRoot -Leaf
if (Test-Path (Join-Path $PSScriptRoot 'src\SMJobsSystem.h')) { $ModName = 'SMJobsSystem' }
elseif (Test-Path (Join-Path $PSScriptRoot 'src\WokyMenu.h')) { $ModName = 'WokyMenu' }
$src = $PSScriptRoot
$out = Join-Path $src 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$header = Join-Path $src "src\$ModName.h"
$version = (Select-String -Path $header -Pattern '#define \w+_VERSION\s+"([^"]+)"').Matches[0].Groups[1].Value

# --- MSVC environment ---------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = $null
if (Test-Path $vswhere) { $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
if (-not $vsPath) {
    $vsPath = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio\*\*", "$env:ProgramFiles\Microsoft Visual Studio\*\*" -Directory -ErrorAction SilentlyContinue |
        Where-Object { Test-Path "$($_.FullName)\VC\Auxiliary\Build\vcvars64.bat" } | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $vsPath) { throw 'Visual Studio C++ build tools (x64) not found. Install "Desktop development with C++".' }
cmd /c "`"$vsPath\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
}

# --- compile ------------------------------------------------------------------
$common = '/nologo', '/O2', '/MT', '/EHsc', '/std:c++17', '/W3', '/utf-8', '/DUNICODE', '/D_UNICODE', '/D_CRT_SECURE_NO_WARNINGS', '/DNDEBUG'
# keep local folder names out of the DLL (release build, no asserts, trimmed paths)
$common += "/d1trimfile:$src\"
$includes = @("/I$src\include", "/I$src\third_party\imgui")
if (Test-Path "$src\third_party\ImGuiColorTextEdit") { $includes += "/I$src\third_party\ImGuiColorTextEdit" }
$sources = @(Get-ChildItem (Join-Path $src 'src') -Filter *.cpp | ForEach-Object FullName)
$objDir = Join-Path $out 'obj'
New-Item -ItemType Directory -Force $objDir | Out-Null
Push-Location $objDir
try {
    & cl @common @includes @sources /LD "/Fe$(Join-Path $out "$ModName.dll")" /link /NOLOGO user32.lib kernel32.lib
    if ($LASTEXITCODE -ne 0) { throw "build of $ModName failed" }
} finally { Pop-Location }
Write-Host "Built $ModName $version -> $(Join-Path $out "$ModName.dll")"

# Lays out the files exactly as they go into the game folder.
function Stage-Mod($root) {
    $mods = Join-Path $root 'SMLoader\mods'
    $data = Join-Path $root "SMLoader\$ModName"
    New-Item -ItemType Directory -Force $mods, (Join-Path $data 'fonts\licenses') | Out-Null
    Copy-Item (Join-Path $out "$ModName.dll") $mods -Force
    foreach ($f in Get-ChildItem (Join-Path $src 'assets\fonts') -File) {
        $dest = Join-Path $data "fonts\$($f.Name)"
        if (-not (Test-Path $dest)) { Copy-Item $f.FullName $dest }
    }
    Copy-Item (Join-Path $src 'assets\fonts\licenses\*') (Join-Path $data 'fonts\licenses') -Force
    foreach ($f in Get-ChildItem (Join-Path $src 'src') -Filter *.lua -File) { Copy-Item $f.FullName $data -Force }
}

# --- package ------------------------------------------------------------------
if ($Package) {
    $dist = Join-Path $src 'dist'
    $stage = Join-Path $dist 'stage'
    Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
    Stage-Mod $stage
    Copy-Item (Join-Path $src 'LICENSE'), (Join-Path $src 'THIRD_PARTY_NOTICES.md') $stage
    # full licence texts of the code compiled into the DLL (MIT requires them)
    $lic = Join-Path $stage 'licenses'
    New-Item -ItemType Directory -Force $lic | Out-Null
    Copy-Item (Join-Path $src 'third_party\imgui\LICENSE.txt') (Join-Path $lic 'DearImGui-LICENSE.txt')
    $tl = Join-Path $src 'third_party\ImGuiColorTextEdit\LICENSE'
    if (Test-Path $tl) { Copy-Item $tl (Join-Path $lic 'ImGuiColorTextEdit-LICENSE.txt') }
    Copy-Item (Join-Path $src 'docs\INSTALL.txt') (Join-Path $stage 'README.txt')
    $zip = Join-Path $dist "$ModName-v$version.zip"
    Remove-Item $zip -ErrorAction SilentlyContinue
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip
    Remove-Item $stage -Recurse -Force
    Write-Host "Packaged: $zip"
}

if (-not $Install) { return }

# --- install ------------------------------------------------------------------
if (-not $GameDir) {
    $candidates = @()
    $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if ($steam) {
        $candidates += Join-Path $steam 'steamapps\common\Scrap Mechanic'
        $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
        if (Test-Path $vdf) {
            foreach ($m in (Select-String -Path $vdf -Pattern '"path"\s+"([^"]+)"').Matches) {
                $candidates += Join-Path ($m.Groups[1].Value -replace '\\\\', '\') 'steamapps\common\Scrap Mechanic'
            }
        }
    }
    $GameDir = $candidates | Where-Object { Test-Path (Join-Path $_ 'Release\ScrapMechanic.exe') } | Select-Object -First 1
    if (-not $GameDir) { throw 'Scrap Mechanic not found - pass -GameDir "<path to Scrap Mechanic>".' }
}
if (Get-Process ScrapMechanic -ErrorAction SilentlyContinue) { throw 'Close Scrap Mechanic before installing.' }
if (-not (Test-Path (Join-Path $GameDir 'Release\winmm.dll'))) { Write-Warning 'SMLoader is not installed (no Release\winmm.dll) - get it from https://github.com/CazymirTM/SMLoader' }
Stage-Mod $GameDir
Write-Host "Installed $ModName into $(Join-Path $GameDir 'SMLoader')"
