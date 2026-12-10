@echo off
REM Copyright Epic Games, Inc. All Rights Reserved.
REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
REM
REM Builds the Linux x86_64 and aarch64 SymsLib static libraries on a Windows host with UAT BuildCMakeLib, using the
REM shared CMake toolchain in Engine/Source/ThirdParty/CMake/PlatformScripts/Unix and the Linux toolchain pinned in
REM Engine/Config/Linux/Linux_SDK.json.
REM
REM The results keep the existing layout that SymsLib.Build.cs expects:
REM   lib/Unix/<triple>/libsyms_fPIC.a    (Release)
REM   lib/Unix/<triple>/libsymsd_fPIC.a   (Debug)
REM
REM Usage: BuildForLinux.bat [changelist]
REM   The libraries are opened in the given changelist, or in the default changelist if none is given.

setlocal

REM Full paths without "." or ".." segments, which p4 does not map to the client
for %%I in ("%~dp0.") do set "SYMSLIB_ROOT=%%~fI"
for %%I in ("%~dp0..\..\..") do set "ENGINE_ROOT=%%~fI"
set "P4_CHANGELIST=default"
if not "%~1"=="" set "P4_CHANGELIST=%~1"
set "P4_OUTPUT=%TEMP%\BuildForLinux_p4_%RANDOM%%RANDOM%.txt"

REM Unix.cmake requires LINUX_MULTIARCH_ROOT, and UAT does not set it for CMake. Default it to the toolchain version the
REM engine expects. PowerShell reads the engine path from the environment so that no path character can end its string.
if not defined LINUX_MULTIARCH_ROOT (
	if not defined UE_SDKS_ROOT (
		echo ERROR: Set LINUX_MULTIARCH_ROOT, or UE_SDKS_ROOT so it can be found.
		exit /b 1
	)
	for /f "usebackq delims=" %%V in (`powershell -NoProfile -Command "(Get-Content -LiteralPath (Join-Path $env:ENGINE_ROOT 'Config\Linux\Linux_SDK.json') -Raw | ConvertFrom-Json).MainVersion"`) do (
		set "LINUX_MULTIARCH_ROOT=%UE_SDKS_ROOT%\HostWin64\Linux_x64\%%V"
	)
)
if not exist "%LINUX_MULTIARCH_ROOT%" (
	echo ERROR: Linux toolchain not found at "%LINUX_MULTIARCH_ROOT%".
	exit /b 1
)
echo Using Linux toolchain "%LINUX_MULTIARCH_ROOT%"

call :BuildArch x86_64-unknown-linux-gnu || goto :Failed
call :BuildArch aarch64-unknown-linux-gnueabi || goto :Failed

del /q "%P4_OUTPUT%" 2>nul
echo.
echo Done. Libraries are opened in changelist %P4_CHANGELIST%.
exit /b 0

:Failed
del /q "%P4_OUTPUT%" 2>nul
exit /b 1

:BuildArch
set "ARCH=%~1"
set "ARCH_LIB_DIR=%SYMSLIB_ROOT%\lib\Unix\%ARCH%"

call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib ^
	-TargetPlatform=Unix ^
	-TargetArchitecture=%ARCH% ^
	-TargetLib=SymsLib ^
	-TargetLibVersion=syms ^
	-TargetRootDir="%SYMSLIB_ROOT%" ^
	-TargetLibSourcePath="%SYMSLIB_ROOT%" ^
	-TargetConfigs=Debug+Release ^
	-LibOutputPath=lib ^
	-CMakeGenerator=Makefile ^
	-SkipCreateChangelist
if errorlevel 1 (
	echo ERROR: BuildCMakeLib failed for %ARCH%.
	exit /b 1
)

REM BuildCMakeLib writes lib/Unix/<triple>/<Config>/libsyms.a. Move the results to the names SymsLib.Build.cs links.
call :InstallLib "%ARCH_LIB_DIR%\Release\libsyms.a" "%ARCH_LIB_DIR%\libsyms_fPIC.a" || exit /b 1
call :InstallLib "%ARCH_LIB_DIR%\Debug\libsyms.a" "%ARCH_LIB_DIR%\libsymsd_fPIC.a" || exit /b 1
rmdir /s /q "%ARCH_LIB_DIR%\Release" "%ARCH_LIB_DIR%\Debug"
exit /b 0

REM Copies a build output over a library and opens it in Perforce. Whether to edit or add comes from the depot, not
REM from whether the file exists locally, and the result is checked by asking Perforce whether the file is now open.
:InstallLib
if not exist "%~1" (
	echo ERROR: Expected build output "%~1" is missing.
	exit /b 1
)
call :P4 fstat -T headAction "%~2" || exit /b 1
set "IN_DEPOT="
findstr /b /c:"info1: headAction " "%P4_OUTPUT%" | findstr /v /c:"delete" >nul && set "IN_DEPOT=1"
if defined IN_DEPOT (
	call :P4 edit -c %P4_CHANGELIST% "%~2" || exit /b 1
	call :CheckOpened "%~2" || exit /b 1
	copy /y "%~1" "%~2" >nul || exit /b 1
) else (
	copy /y "%~1" "%~2" >nul || exit /b 1
	call :P4 add -c %P4_CHANGELIST% "%~2" || exit /b 1
	call :CheckOpened "%~2" || exit /b 1
)
echo Installed %~2
exit /b 0

:CheckOpened
call :P4 fstat -T action "%~1" || exit /b 1
findstr /b /c:"info1: action " "%P4_OUTPUT%" >nul
if errorlevel 1 (
	echo ERROR: "%~1" is not open in Perforce.
	exit /b 1
)
exit /b 0

REM Runs p4 with tagged output. p4 exits 0 for many per-file errors (e.g. "not on client"), so success needs both an
REM "exit: 0" line, which a p4 that failed to start or a lost output file cannot produce, and no "error:" line.
:P4
p4 -s %* > "%P4_OUTPUT%" 2>&1
findstr /b /c:"exit: 0" "%P4_OUTPUT%" >nul
if errorlevel 1 goto :P4Failed
findstr /b /c:"error:" "%P4_OUTPUT%" >nul
if not errorlevel 1 goto :P4Failed
exit /b 0

:P4Failed
type "%P4_OUTPUT%" 2>nul
echo ERROR: p4 %1 failed.
exit /b 1
