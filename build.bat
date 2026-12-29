@echo off
setlocal enabledelayedexpansion
echo ====================================================================
echo  Building WOLED Smooth Gradation v1.5.2 (C++20 / DX11 + DComp)
echo ====================================================================

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo [ERROR] Visual Studio Build Tools not found!
    pause
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    set "VSINSTALL=%%i"
)

if "%VSINSTALL%"=="" (
    echo [ERROR] MSVC x64 C++ compiler not found.
    pause
    exit /b 1
)

call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul

echo Compiling icon resources...
rc.exe /nologo /fo resource.res resource.rc
if %errorlevel% neq 0 (
    echo [ERROR] Resource compilation failed.
    pause
    exit /b 1
)

echo Compiling C++20 / DirectX 11 / DirectComposition executable...
cl.exe /nologo /std:c++20 /O2 /Oi /Ot /GL /EHsc /DUNICODE /D_UNICODE /W3 ^
    main.cpp resource.res "/Fe:WOLED Smooth Gradation.exe" ^
    /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF

if %errorlevel% neq 0 (
    echo [ERROR] Build failed.
    pause
    exit /b 1
)

del /q main.obj resource.res 2>nul
echo.
echo [SUCCESS] Built "WOLED Smooth Gradation.exe" (v1.5.2)
pause
