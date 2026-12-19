# Packs Grudgeborn into one installable mod archive (Data-folder layout, ready for MO2 / Vortex / manual install).
#   .\tools\package.ps1            build Release, run sim_test, then pack
#   .\tools\package.ps1 -NoBuild   pack what is already in build\Release
# Output: dist\Grudgeborn-<version>.zip  (version from CMakeLists.txt's project(VERSION)).
# Rerun after every change; the archive is rebuilt from scratch each time.
#
# Archive layout (paths are relative to the game's Data folder):
#   SKSE\Plugins\Grudgeborn.dll
#   SKSE\Plugins\Grudgeborn\*.json, Grudgeborn.ini     data the DLL reads at startup
#   Grudgeborn.esp                                      if built (build\plugin\, from data\plugin\*.json)
#   Seq\Grudgeborn.seq                                  with it (the Start Game Enabled quests that own dialogue)
#   Magelight\Grudgeborn\*                             the pages (ui\Magelight\Grudgeborn), for Magelight UI
#   Docs\Grudgeborn\README.md, LICENSE
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

$version = (Select-String -Path CMakeLists.txt -Pattern 'project\(Grudgeborn VERSION ([0-9.]+)').Matches[0].Groups[1].Value
if (-not $version) { throw 'No project(Grudgeborn VERSION x.y.z) in CMakeLists.txt' }

if (-not $NoBuild) {
    $cmake = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    & $cmake --build build --config Release -- /m /v:m
    if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
    $result = & .\build\Release\sim_test.exe data 40 | Select-Object -Last 1
    if ($result -ne 'ALL CHECKS PASSED') { throw "sim_test failed: $result" }
}

$dll = 'build\Release\Grudgeborn.dll'
if (-not (Test-Path $dll)) { throw "$dll not found: build first" }

$stage = Join-Path $root 'dist\stage'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
$plugins = New-Item -ItemType Directory -Force (Join-Path $stage 'SKSE\Plugins\Grudgeborn')

Copy-Item $dll (Join-Path $stage 'SKSE\Plugins')
# Runtime data. camp_proposals.json is a tools-only list (resolve_forms.py), not read by the game.
Get-ChildItem data -File | Where-Object { $_.Extension -in '.json', '.ini' -and $_.Name -ne 'camp_proposals.json' } |
    Copy-Item -Destination $plugins

if (Test-Path 'build\plugin\Grudgeborn.esp') { Copy-Item 'build\plugin\Grudgeborn.esp' $stage }
# The Seq file (as the Creation Kit writes it): Start Game Enabled quests with dialogue stay silent without it.
if (Test-Path 'build\plugin\Seq\Grudgeborn.seq') {
    $seq = New-Item -ItemType Directory -Force (Join-Path $stage 'Seq')
    Copy-Item 'build\plugin\Seq\Grudgeborn.seq' $seq
}
if (-not (Test-Path 'ui\Magelight\Grudgeborn\menu.html')) { throw 'ui\Magelight\Grudgeborn\menu.html not found' }
$pages = New-Item -ItemType Directory -Force (Join-Path $stage 'Magelight')
Copy-Item 'ui\Magelight\Grudgeborn' $pages -Recurse
$docs = New-Item -ItemType Directory -Force (Join-Path $stage 'Docs\Grudgeborn')
Copy-Item README.md, LICENSE $docs

$zip = Join-Path $root "dist\Grudgeborn-$version.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
# Written by hand, not Compress-Archive: Windows PowerShell 5.1's Compress-Archive stores '\' in entry names, which
# some mod managers and every non-Windows unzip read as part of the file name.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$z = [IO.Compression.ZipFile]::Open($zip, 'Create')
try {
    Get-ChildItem $stage -Recurse -File | ForEach-Object {
        $name = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $_.FullName, $name, 'Optimal')
    }
} finally { $z.Dispose() }
Remove-Item $stage -Recurse -Force

Write-Host "Packed $zip"
$z = [IO.Compression.ZipFile]::OpenRead($zip)
try { $z.Entries | ForEach-Object { '  {0,9:N0}  {1}' -f $_.Length, $_.FullName } } finally { $z.Dispose() }
