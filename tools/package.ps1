# Packs Grudgeborn into one installable mod archive (Data-folder layout, ready for MO2 / Vortex / manual install).
#   .\tools\package.ps1            build Release, run sim_test, then pack
#   .\tools\package.ps1 -NoBuild   pack what is already in build\Release
#   .\tools\package.ps1 -Tag alpha -Voices <folder>
#       -Tag adds a pre-release suffix: Grudgeborn-<version>-alpha.zip
#       -Voices also packs the optional voice pack from <folder> (tools/voice_lines.py build's stage, or a deployed mod
#       folder): its Sound\Voice\Grudgeborn.esp\** and SKSE\Plugins\Grudgeborn\voice_clips.json, as
#       Grudgeborn-Voices-<version>[-tag].zip. Nothing else of that folder goes in.
#   .\tools\package.ps1 -NoBuild -Tag alpha -Se build\se
#       the release: one archive for both games. -Se names a second build folder, configured with -DGB_SKYRIM_SE=ON from
#       the same source; the archive gets an installer (fomod\, for MO2 and Vortex) that asks for the game version and
#       has the one found ticked. Everything but the DLL is shared.
# Output: dist\Grudgeborn-<version>.zip  (version from CMakeLists.txt's project(VERSION)).
# Rerun after every change; the archive is rebuilt from scratch each time.
#
# Archive layout (paths are relative to the game's Data folder):
#   SKSE\Plugins\Grudgeborn.dll
#   SKSE\Plugins\Grudgeborn\*.json, Grudgeborn.ini     data the DLL reads at startup
#   Grudgeborn.esp                                      if built (build\plugin\, from data\plugin\*.json)
#   Seq\Grudgeborn.seq                                  with it (the Start Game Enabled quests that own dialogue)
#   Magelight\Grudgeborn\*                             the pages (ui\Magelight\Grudgeborn), for Magelight UI
#   Docs\Grudgeborn\README.txt, README.md, LICENSE.txt (GPL-3.0)
param([switch]$NoBuild, [string]$Tag = '', [string]$Voices = '', [string]$Se = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

$version = (Select-String -Path CMakeLists.txt -Pattern 'project\(Grudgeborn VERSION ([0-9.]+)').Matches[0].Groups[1].Value
if (-not $version) { throw 'No project(Grudgeborn VERSION x.y.z) in CMakeLists.txt' }
if ($Tag) { $version = "$version-$Tag" }
# A build configured with GB_SKYRIM_SE=ON is the 1.5.97 version: its archive always says so.
$isSe = (Test-Path build\CMakeCache.txt) -and (Select-String -Path build\CMakeCache.txt -Pattern '^GB_SKYRIM_SE:BOOL=ON' -Quiet)
if ($isSe -and $Se) { throw 'build\ is itself the 1.5.97 build: configure it without GB_SKYRIM_SE for the shared archive' }
if ($isSe) { $version = "$version-SE-1.5.97" }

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
# Runtime data. camp_proposals.json (resolve_forms.py) and voice_emotions.json (voice_takes.py) are for the tools only.
Get-ChildItem data -File | Where-Object { $_.Extension -in '.json', '.ini' -and $_.Name -notin 'camp_proposals.json', 'voice_emotions.json' } |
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
# The stance of the dead in the menu, and the small textures their marks are painted on (liveview.cpp, facepaint.cpp).
foreach ($f in 'ui\meshes\Grudgeborn\defeated.hkx', 'ui\textures\Grudgeborn\face0.dds') { if (-not (Test-Path $f)) { throw "$f not found" } }
foreach ($d in 'meshes', 'textures') { $to = New-Item -ItemType Directory -Force (Join-Path $stage $d); Copy-Item "ui\$d\Grudgeborn" $to -Recurse }
if (-not (Test-Path 'assets\Sound\FX\Grudgeborn\GB_NemesisIntro.wav')) { throw 'assets\Sound is missing its sound' }
Copy-Item 'assets\Sound' $stage -Recurse
$docs = New-Item -ItemType Directory -Force (Join-Path $stage 'Docs\Grudgeborn')
Copy-Item README.txt, README.md, LICENSE.txt $docs
if ($isSe) { Copy-Item docs\README-1.5.97.txt $docs }

if ($Se) {  # shared files in Common, one folder with the DLL for each game version
    $seDll = Join-Path $Se 'Release\Grudgeborn.dll'
    if (-not (Test-Path $seDll) -or -not (Select-String -Path (Join-Path $Se 'CMakeCache.txt') -Pattern '^GB_SKYRIM_SE:BOOL=ON' -Quiet)) {
        throw "$Se holds no 1.5.97 build (GB_SKYRIM_SE=ON)"
    }
    $newest = (Get-ChildItem core, plugin -Recurse -File -Include *.cpp, *.h | Sort-Object LastWriteTime | Select-Object -Last 1)
    foreach ($d in $dll, $seDll) {
        if ((Get-Item $d).LastWriteTime -lt $newest.LastWriteTime) { throw "$d is older than $($newest.Name): build both first" }
    }
    $shared = Join-Path $root 'dist\stage-shared'
    if (Test-Path $shared) { Remove-Item $shared -Recurse -Force }
    $common = New-Item -ItemType Directory -Force (Join-Path $shared 'Common')
    Get-ChildItem $stage | Move-Item -Destination $common
    foreach ($v in @{ n = 'Skyrim 1.6'; d = $dll }, @{ n = 'Skyrim 1.5.97'; d = $seDll }) {
        $to = New-Item -ItemType Directory -Force (Join-Path $shared "$($v.n)\SKSE\Plugins")
        if ($v.d -eq $dll) { Move-Item (Join-Path $common 'SKSE\Plugins\Grudgeborn.dll') $to } else { Copy-Item $v.d $to }
    }
    $seDocs = New-Item -ItemType Directory -Force (Join-Path $shared 'Skyrim 1.5.97\Docs\Grudgeborn')
    Copy-Item docs\README-1.5.97.txt $seDocs
    $fomod = New-Item -ItemType Directory -Force (Join-Path $shared 'fomod')
    Copy-Item tools\fomod\ModuleConfig.xml $fomod
    $info = [IO.File]::ReadAllText((Join-Path $root 'tools\fomod\info.xml')).Replace('@VERSION@', $version)
    [IO.File]::WriteAllText((Join-Path $fomod 'info.xml'), $info, (New-Object Text.UTF8Encoding $false))
    Remove-Item $stage -Recurse -Force
    $stage = $shared
}

# Written by hand, not Compress-Archive: Windows PowerShell 5.1's Compress-Archive stores '\' in entry names, which
# some mod managers and every non-Windows unzip read as part of the file name.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
function Write-Pack([string]$from, [string]$zip, [switch]$Quiet) {
    if (Test-Path $zip) { Remove-Item $zip -Force }
    $z = [IO.Compression.ZipFile]::Open($zip, 'Create')
    try {
        Get-ChildItem $from -Recurse -File | ForEach-Object {
            $name = $_.FullName.Substring($from.Length + 1).Replace('\', '/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $_.FullName, $name, 'Optimal')
        }
    } finally { $z.Dispose() }
    Write-Host "Packed $zip"
    $z = [IO.Compression.ZipFile]::OpenRead($zip)
    try {
        if ($Quiet) { '  {0:N0} files, {1:N0} bytes' -f $z.Entries.Count, ($z.Entries | Measure-Object Length -Sum).Sum }
        else { $z.Entries | ForEach-Object { '  {0,9:N0}  {1}' -f $_.Length, $_.FullName } }
    } finally { $z.Dispose() }
}

Write-Pack $stage (Join-Path $root "dist\Grudgeborn-$version.zip")
Remove-Item $stage -Recurse -Force

if ($Voices) {
    $src = (Resolve-Path $Voices).Path
    $clips = Join-Path $src 'SKSE\Plugins\Grudgeborn\voice_clips.json'
    $sound = Join-Path $src 'Sound\Voice\Grudgeborn.esp'
    if (-not (Test-Path $clips) -or -not (Test-Path $sound)) { throw "$Voices has no voice_clips.json or Sound\Voice\Grudgeborn.esp" }
    $vstage = Join-Path $root 'dist\stage-voices'
    if (Test-Path $vstage) { Remove-Item $vstage -Recurse -Force }
    $vp = New-Item -ItemType Directory -Force (Join-Path $vstage 'SKSE\Plugins\Grudgeborn')
    Copy-Item $clips $vp
    $vs = New-Item -ItemType Directory -Force (Join-Path $vstage 'Sound\Voice')
    Copy-Item $sound $vs -Recurse
    Write-Pack $vstage (Join-Path $root "dist\Grudgeborn-Voices-$version.zip") -Quiet
    Remove-Item $vstage -Recurse -Force
}
