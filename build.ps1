# Configure + build with Visual Studio 18's bundled CMake and vcpkg.
#   .\build.ps1          plugin DLL + sim_test
#   .\build.ps1 -Core    only the headless core and sim_test (fast)
param([switch]$Core)
$ErrorActionPreference = 'Stop'
$vs = 'C:\Program Files\Microsoft Visual Studio\18\Community'
$env:VCPKG_ROOT = "$vs\VC\vcpkg"
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
Set-Location $PSScriptRoot
& $cmake --preset default; if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($Core) { & $cmake --build --preset core } else { & $cmake --build --preset default }
exit $LASTEXITCODE
