@REM Copyright Epic Games, Inc. All Rights Reserved.
@echo off

REM (Re)generate libLiteRt.lib import library from the prebuilt libLiteRt.dll.
REM
REM Why this is needed:
REM   The header-only litert::* C++ wrappers in NNELiteRTCxx inline-expand into
REM   the consumer's translation units (e.g. UnrealEditor-NNERuntimeLiteRT.dll),
REM   emitting direct LiteRt* C-API callsites. Without an import library the
REM   linker cannot resolve those symbols at link time.
REM
REM Why static linking is safe here:
REM   NNELiteRT.Build.cs marks libLiteRt.dll as PublicDelayLoadDLLs, so the DLL
REM   is not auto-loaded at .exe startup. NNERuntimeLiteRTModule::StartupModule
REM   loads it manually via FPlatformProcess::GetDllHandle, then by the time
REM   any LiteRt* function is invoked the DLL is already mapped. The .lib's
REM   references resolve against the loaded module at runtime via Windows'
REM   delay-load thunk machinery.
REM
REM When to re-run:
REM   - libLiteRt.dll is replaced with a new SDK build (export set may change)
REM   - linker reports new LiteRt* unresolved externals (a header-only wrapper
REM     started inline-expanding a previously-unused C entry point)
REM
REM Inputs:
REM   ../../../../../Binaries/ThirdParty/NNELiteRT/Win64/libLiteRt.dll
REM
REM Output (committed to P4 under ../../lib/Win64/Release/):
REM   libLiteRt.lib  — import library
REM
REM The intermediate libLiteRt.def and the lib byproduct libLiteRt.exp are both
REM deleted after the build; only the .lib is kept (regenerable from the DLL).

setlocal

REM vcvarsall: prefer the path _Preflight.bat exported; discover locally so the
REM bat also runs standalone.
if not defined VCVARSALL_PATH (
    for %%E in (Enterprise Professional Community BuildTools) do (
        if not defined VCVARSALL_PATH if exist "C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat" (
            set "VCVARSALL_PATH=C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat"
        )
    )
)
if not defined VCVARSALL_PATH (
    echo [X] vcvarsall.bat not found under "C:\Program Files\Microsoft Visual Studio\2022"; set VCVARSALL_PATH. 1>&2
    exit /b 1
)
call "%VCVARSALL_PATH%" x64 >nul

set MODULE_ROOT=%~dp0..\..
set DLL=%MODULE_ROOT%\..\..\..\Binaries\ThirdParty\NNELiteRT\Win64\libLiteRt.dll
set OUT_DIR=%MODULE_ROOT%\lib\Win64\Release
set DEF=%OUT_DIR%\libLiteRt.def
set LIB=%OUT_DIR%\libLiteRt.lib
set EXP=%OUT_DIR%\libLiteRt.exp

if not exist "%DLL%" (
    echo Cannot find %DLL%
    exit /b 1
)

if not exist "%OUT_DIR%" (
    mkdir "%OUT_DIR%"
)
REM Synced P4 outputs are read-only; regeneration overwrites in place (the
REM installer reconciles afterward). Clear the bit up front.
attrib -R "%OUT_DIR%\*" >nul 2>&1

REM Step 1 — extract export list from DLL into a .def file
echo Generating %DEF% ...
echo LIBRARY libLiteRt> "%DEF%"
echo EXPORTS>> "%DEF%"
for /f "skip=19 tokens=4" %%A in ('dumpbin /exports "%DLL%"') do (
    if not "%%A"=="" if not "%%A"=="Summary" echo     %%A>> "%DEF%"
)

REM Step 2 — synthesize import library from .def
echo Generating %LIB% ...
lib /DEF:"%DEF%" /OUT:"%LIB%" /MACHINE:X64 || exit /b 1

REM The .def (Step 1) and the .exp `lib /DEF` byproduct are intermediates no
REM consumer needs; delete both so the reconcile can't add them to P4.
del /f /q "%DEF%" "%EXP%" >nul 2>&1

echo.
echo Done. Output:
echo   %LIB%
endlocal
