# Copyright (C) 2026 Suyash Jevaria
# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory)][string]$Toolchain)
$ErrorActionPreference = 'Stop'
$bin = (Resolve-Path (Join-Path $Toolchain 'bin')).Path
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory build/detail -Force | Out-Null
    & "$bin\windres.exe" -i TwinFrame.rc -o build/icon.o
    if ($LASTEXITCODE) { throw 'Resource compilation failed' }
    $flags = @('-std=c++17','-static','-O2','-Wall','-Wextra','-s','build/icon.o',
        '-ld3d11','-ldxgi','-ld3dcompiler_47','-lwindowscodecs','-lole32','-luser32',
        '-lshell32','-luuid','-lgdi32','-lruntimeobject','-ldwmapi','-lwinmm','-lcomctl32','-lpdh')
    & "$bin\clang++.exe" @flags -mwindows TwinFrame.cpp -o build/FlightLab.exe
    if ($LASTEXITCODE) { throw 'App build failed' }
    foreach($pair in @('assistant_tests','detail_checks','motion_checks')){
        & "$bin\clang++.exe" @flags "$pair.cpp" -o "build/$pair.exe"
        if ($LASTEXITCODE) { throw "Failed to compile $pair" }
    }
    $app = Get-Item build/FlightLab.exe
    if ($app.VersionInfo.CompanyName -ne 'Suyash Jevaria') { throw 'Missing version resources' }
    Write-Output "Built Flight Lab $($app.VersionInfo.FileVersion)"
} finally {
    Pop-Location
}
