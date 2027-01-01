# Packs the Crimson Books patch (patches\crimson-books), a mod of its own: dist\Grudgeborn-Crimson-Books-Patch-<version>.zip.
# The DLL comes from build\se, whose CommonLib has both games' addresses: one file for 1.5.97 and 1.6 alike.
param([string]$Version = '1.0')
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$dll = 'build\se\Release\GrudgebornCrimsonBooks.dll'
if (-not (Test-Path $dll)) { throw "$dll not found: build it first (build\se, target GrudgebornCrimsonBooks)" }
$stage = "dist\stage-crimson-$Version"
$plugins = New-Item -ItemType Directory -Force "$stage\SKSE\Plugins"
Copy-Item $dll, 'patches\crimson-books\GrudgebornCrimsonBooks.ini' $plugins -Force
$docs = New-Item -ItemType Directory -Force "$stage\Docs\Grudgeborn - Crimson Books"
Copy-Item 'patches\crimson-books\README.txt' $docs -Force
Copy-Item 'LICENSE.txt' "$docs\LICENSE.txt" -Force
$zip = "dist\Grudgeborn-Crimson-Books-Patch-$Version.zip"
# By hand, not Compress-Archive: that one stores '\' in the names (see package.ps1).
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$from = (Resolve-Path $stage).Path
$full = Join-Path (Get-Location) $zip
if (Test-Path $full) { Remove-Item $full -Force }
$z = [IO.Compression.ZipFile]::Open($full, 'Create')
try {
    Get-ChildItem $from -Recurse -File | ForEach-Object {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $_.FullName, $_.FullName.Substring($from.Length + 1).Replace('\', '/'), 'Optimal')
    }
} finally { $z.Dispose() }
Get-Item $zip | Select-Object Name, Length
