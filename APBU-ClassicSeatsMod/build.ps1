$ErrorActionPreference = 'Stop'
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual C++ build tools are required.' }
$vc = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force build | Out-Null
    $script = @"
@echo off
setlocal
set "TEMP=%CD%\build"
set "TMP=%TEMP%"
call "$vc" >nul
if errorlevel 1 exit /b 1
set opts=/nologo /O2 /utf-8 /Gy /Gw /MD /std:c++17 /EHsc /W3 /wd4191 /DUNICODE /D_UNICODE /Isrc
set opts=%opts% /DNOMINMAX /I"..\APBU-AirbusChaosMod\src" /I"..\aerodynamics"
py -3.11 -B "..\APBU-AirbusChaosMod\embedded.py"
if errorlevel 1 exit /b 7
pushd build
rc /nologo warnings.rc
if errorlevel 1 exit /b 8
popd
set libs=user32.lib gdi32.lib gdiplus.lib shell32.lib winmm.lib
cl %opts% /LD src\classic_core.cpp /Fo:build\classic_core.obj /Fe:build\APBU_ClassicCore.dll build\warnings.res %libs% /link /OPT:REF /OPT:ICF /IMPLIB:build\APBU_ClassicCore.lib
if errorlevel 1 exit /b 2
cl %opts% tests\test_classic_core.cpp /Fe:build\test_classic_core.exe /Fo:build\test_classic_core.obj %libs%
if errorlevel 1 exit /b 3
build\test_classic_core.exe
exit /b %ERRORLEVEL%
"@
    Set-Content -LiteralPath build\do_build.bat -Value $script -Encoding Default
    & .\build\do_build.bat
    if ($LASTEXITCODE) { throw "Build or tests failed ($LASTEXITCODE)" }
} finally { Pop-Location }
