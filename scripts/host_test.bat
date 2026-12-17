@echo off
rem Compiles and runs one host unit test with MSVC (the CMake test targets are
rem UNIX-gated so the Windows build does not build them).
rem   scripts\host_test.bat <test_name> <source.c> [more sources...]
rem   e.g. scripts\host_test.bat gpu_profile_test src\gpu_profile.c
setlocal EnableDelayedExpansion
set "NAME=%~1"
set "SCRIPT_DIR=%~dp0"
set "EXTRA="
:args
shift
if "%~1"=="" goto args_done
set "EXTRA=%EXTRA% "%~1""
goto args
:args_done
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
if exist "!VSWHERE!" for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR set "VSDIR=C:\Program Files\Microsoft Visual Studio\2022\Community"
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (
    echo Visual Studio with the C++ workload not found 1>&2
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%SCRIPT_DIR%.."
if not exist build mkdir build
if not exist build\build_info.h (
    >build\build_info.h echo #define SSX3_BUILD_COMMIT "dev"
    >>build\build_info.h echo #define SSX3_BUILD_DATE ""
)
cl /nologo /W3 /D_CRT_SECURE_NO_WARNINGS /I build /I tests /Fe:build\%NAME%.exe /Fo:build\ tests\%NAME%.c %EXTRA% || exit /b 1
build\%NAME%.exe
exit /b %errorlevel%
