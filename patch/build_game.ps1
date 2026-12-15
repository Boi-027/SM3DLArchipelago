# Builds the game with the Archipelago client from a patched 3D Land Recompiled source.
# Everything it needs (compiler, Python, SDL...) is downloaded and checked by that project's own scripts.
param(
    [Parameter(Mandatory)] [string] $Source,
    [Parameter(Mandatory)] [string] $Output,
    [string] $Cartridge,
    [string] $Language = 'en'
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
. "$Source/scripts/common.ps1"
. "$Source/scripts/portable_tools.ps1"

Write-Host 'Build stage: Preparing dependencies'
Initialize-Sm3dlPortableTools
& "$Source/scripts/prepare.ps1" -Cartridge $Cartridge -Portable

# After prepare.ps1, which is the part that needs the untouched source's own tools.
Write-Host 'Build stage: Adding Archipelago'
& "$Source/build/p/python/python.exe" "$PSScriptRoot/patch_runtime.py" $Source
if ($LASTEXITCODE) { throw 'Could not add the Archipelago client.' }

Write-Host 'Build stage: Compiling the game'
if (!$env:CMAKE_BUILD_PARALLEL_LEVEL) { $env:CMAKE_BUILD_PARALLEL_LEVEL = Get-Sm3dlBuildJobs }
Build-Sm3dlPortable 'Release' 'OFF'

Write-Host 'Build stage: Writing game files'
& "$Source/scripts/package.ps1" -Portable -OutputDirectory $Output -Language $Language
Move-Item -LiteralPath "$Output/SuperMario3DLandRecompiled.exe" -Destination "$Output/SuperMario3DLandArchipelago.exe" -Force
& "$Source/build/p/python/python.exe" "$PSScriptRoot/medal.py" "$Output/SM3DL-EUR.cxi" "$Output/archipelago"
if ($LASTEXITCODE) { throw 'Could not make the Archipelago medal.' }
Write-Host 'Build stage: Done'
