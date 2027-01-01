param([switch]$Package)
$ErrorActionPreference = 'Stop'
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual C++ build tools are required.' }
$vc = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force build | Out-Null
    $packageFlag = if($Package){"1"}else{"0"}
    $script = @"
@echo off
setlocal
set "TEMP=%CD%\build"
set "TMP=%TEMP%"
call "$vc" >nul
if errorlevel 1 exit /b 1
set opts=/nologo /O2 /utf-8 /Gy /Gw /MT /std:c++17 /EHsc /W3 /DNOMINMAX /DUNICODE /D_UNICODE /Isrc /Ibuild
set libs=user32.lib gdi32.lib shell32.lib comctl32.lib advapi32.lib ole32.lib uuid.lib
cl %opts% src\main.cpp /Fe:build\APBUModLauncher.exe /Fo:build\main.obj %libs% /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF
if errorlevel 1 exit /b 1
cl %opts% tests\test_launcher.cpp /Fe:build\test_launcher.exe /Fo:build\test_launcher.obj %libs%
if errorlevel 1 exit /b 2
if defined APBU_LAUNCHER_TEST_GAME (
    build\test_launcher.exe
    if errorlevel 1 exit /b 3
)
if "$packageFlag"=="0" exit /b 0
py -3.11 -B pack.py
if errorlevel 1 exit /b 4
pushd build
rc /nologo setup.rc
if errorlevel 1 exit /b 5
popd
cl %opts% /DAPBU_SETUP src\main.cpp build\setup.res /Fe:build\APBU-Setup.exe /Fo:build\setup.obj %libs% /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF
if errorlevel 1 exit /b 6
cl %opts% /DAPBU_MANAGED src\main.cpp /Fe:build\msi-payload\APBUModLauncher.exe /Fo:build\managed.obj %libs% /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF
if errorlevel 1 exit /b 7
cl %opts% /DAPBU_MANAGED /DAPBU_SETUP src\main.cpp /Fe:build\msi-payload\APBU-GameSetup.exe /Fo:build\gamesetup.obj %libs% /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF
if errorlevel 1 exit /b 8
py -3.11 -B package_msi.py
exit /b %ERRORLEVEL%
"@
    Set-Content -LiteralPath build\do_build.bat -Value $script -Encoding Default
    & .\build\do_build.bat
    if ($LASTEXITCODE) { throw "Build or tests failed ($LASTEXITCODE)" }
} finally { Pop-Location }
