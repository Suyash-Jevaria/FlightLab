@echo off
rem Copyright (C) 2026 Suyash Jevaria
rem SPDX-License-Identifier: GPL-3.0-only
setlocal
pushd "%~dp0" || exit /b 1
where cl.exe >nul 2>&1
if errorlevel 1 (
  echo Run build.bat in an x64 Native Tools Command Prompt for VS 2022.
  popd
  exit /b 1
)
rc.exe /nologo /fo TwinFrame.res TwinFrame.rc
if errorlevel 1 (
  popd
  exit /b 1
)
cl.exe /nologo /std:c++17 /EHsc /O2 /MT /W4 /permissive- /utf-8 TwinFrame.cpp TwinFrame.res /Fe:FlightLab.exe /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup runtimeobject.lib dwmapi.lib winmm.lib comctl32.lib d3d11.lib dxgi.lib d3dcompiler.lib windowscodecs.lib ole32.lib shell32.lib user32.lib uuid.lib gdi32.lib pdh.lib
set "rc=%errorlevel%"
popd
exit /b %rc%
