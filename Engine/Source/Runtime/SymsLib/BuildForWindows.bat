@echo off
REM Copyright Epic Games, Inc. All Rights Reserved.
REM Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
REM
REM Builds the Windows SymsLib static libraries (x64 and ARM64, Release and Debug) from SymsLib.sln with MSBuild.
REM The project writes the existing layout that SymsLib.Build.cs expects:
REM   lib/<x64|ARM64>/<Release|Debug>/SymsLib.lib and SymsLib.pdb
REM
REM Usage: BuildForWindows.bat [changelist]
REM   The libraries are opened for edit in the given changelist, or in the default changelist if none is given.
REM
REM Toolchain: the same MSVC that UnrealBuildTool would pick, using Engine/Config/Windows/Windows_SDK.json the same way:
REM   - PreferredVisualCppVersions is matched against the toolset directory name, in order of preference;
REM   - BannedVisualCppVersions and MinimumVisualCppVersion are checked against the version of the toolset's cl.exe.
REM The newest qualifying toolset in the first matching range is used, from any Visual Studio install that has both its
REM x64 and ARM64 compilers. Set SYMSLIB_VCTOOLSVERSION (e.g. 14.50.35717) to force an exact toolset directory instead;
REM the banned and minimum checks still apply.
REM
REM A static library built by a newer MSVC cannot be linked by an older one, so every stream that takes these libraries
REM must build with at least the MSVC used here.

setlocal

REM Full paths without "." or ".." segments, which p4 does not map to the client
for %%I in ("%~dp0.") do set "SYMSLIB_ROOT=%%~fI"
for %%I in ("%~dp0..\..\..") do set "ENGINE_ROOT=%%~fI"
set "P4_CHANGELIST=default"
if not "%~1"=="" set "P4_CHANGELIST=%~1"
set "P4_OUTPUT=%TEMP%\BuildForWindows_p4_%RANDOM%%RANDOM%.txt"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
	echo ERROR: vswhere.exe not found at "%VSWHERE%".
	exit /b 1
)

REM Prints "<toolset dir>|<platform toolset>|<MSBuild.exe>|<cl.exe version>" for the best match, or nothing if no install
REM qualifies. PowerShell reads ENGINE_ROOT and VSWHERE from the environment so that no path character can end its strings.
set "VCTOOLS="
set "PLATFORM_TOOLSET="
set "MSBUILD="
set "CL_VERSION="
for /f "usebackq tokens=1-4 delims=|" %%A in (`powershell -NoProfile -ExecutionPolicy Bypass -Command "function InRange($v, $r) { $p = $r.Split('-'); return ($v -ge [version]$p[0]) -and ($v -le [version]$p[1]) }; $sdk = Get-Content -LiteralPath (Join-Path $env:ENGINE_ROOT 'Config\Windows\Windows_SDK.json') -Raw | ConvertFrom-Json; $banned = @($sdk.BannedVisualCppVersions); $min = [version]$sdk.MinimumVisualCppVersion; if ($env:SYMSLIB_VCTOOLSVERSION) { $ranges = @($env:SYMSLIB_VCTOOLSVERSION + '-' + $env:SYMSLIB_VCTOOLSVERSION) } else { $ranges = @($sdk.PreferredVisualCppVersions) }; $insts = & $env:VSWHERE -all -prerelease -products * -property installationPath; foreach ($r in $ranges) { $best = $null; foreach ($i in $insts) { $msb = Join-Path $i 'MSBuild\Current\Bin\MSBuild.exe'; if (-not (Test-Path -LiteralPath $msb)) { continue }; foreach ($d in Get-ChildItem -LiteralPath (Join-Path $i 'VC\Tools\MSVC') -Directory -ErrorAction SilentlyContinue) { $family = $null; if (-not [version]::TryParse($d.Name, [ref]$family)) { continue }; if (-not (InRange $family $r)) { continue }; $cl64 = Join-Path $d.FullName 'bin\Hostx64\x64\cl.exe'; $clArm64 = Join-Path $d.FullName 'bin\Hostx64\arm64\cl.exe'; if (-not (Test-Path -LiteralPath $cl64) -or -not (Test-Path -LiteralPath $clArm64)) { continue }; $vi = (Get-Item -LiteralPath $cl64).VersionInfo; $cv = [version]::new($vi.ProductMajorPart, $vi.ProductMinorPart, $vi.ProductBuildPart); if ($cv -lt $min) { continue }; $isBanned = $false; foreach ($b in $banned) { if (InRange $cv $b) { $isBanned = $true } }; if ($isBanned) { continue }; if (-not $best -or $family -gt $best.F) { $best = @{ F = $family; Dir = $d.Name; MSBuild = $msb; CV = $cv } } } }; if ($best) { if ($best.F.Minor -ge 50) { $ts = 'v145' } else { $ts = 'v143' }; Write-Output ($best.Dir + '|' + $ts + '|' + $best.MSBuild + '|' + $best.CV); break } }"`) do (
	set "VCTOOLS=%%A"
	set "PLATFORM_TOOLSET=%%B"
	set "MSBUILD=%%C"
	set "CL_VERSION=%%D"
)
if not defined MSBUILD (
	if defined SYMSLIB_VCTOOLSVERSION (
		echo ERROR: No Visual Studio install has a usable MSVC %SYMSLIB_VCTOOLSVERSION% with both the x64 and ARM64 compilers
		echo ^(or its cl.exe version is banned or below the minimum in Windows_SDK.json^).
	) else (
		echo ERROR: No Visual Studio install has an MSVC toolset in the PreferredVisualCppVersions range of Windows_SDK.json
		echo with both the x64 and ARM64 compilers and a cl.exe version that is not banned or below the minimum.
	)
	echo In the Visual Studio Installer, add the x64/x86 and the ARM64 build tools for that MSVC version, e.g.
	echo Microsoft.VisualStudio.Component.VC.14.50.18.0.x86.x64 and Microsoft.VisualStudio.Component.VC.14.50.18.0.ARM64.
	exit /b 1
)
echo Using MSVC %VCTOOLS% ^(cl.exe %CL_VERSION%, %PLATFORM_TOOLSET%^) with "%MSBUILD%"

for %%P in (x64 ARM64) do (
	for %%C in (Release Debug) do (
		call :OpenForEdit "%SYMSLIB_ROOT%\lib\%%P\%%C\SymsLib.lib" || goto :Failed
		call :OpenForEdit "%SYMSLIB_ROOT%\lib\%%P\%%C\SymsLib.pdb" || goto :Failed
	)
)

for %%P in (x64 ARM64) do (
	for %%C in (Release Debug) do (
		call :Build %%C %%P || goto :Failed
	)
)

del /q "%P4_OUTPUT%" 2>nul
echo.
echo Done. Libraries are opened for edit in changelist %P4_CHANGELIST%.
exit /b 0

:Failed
del /q "%P4_OUTPUT%" 2>nul
exit /b 1

:Build
echo.
echo ===== Building SymsLib %1 ^| %2
"%MSBUILD%" "%SYMSLIB_ROOT%\SymsLib.sln" /nologo /m /v:minimal /t:Rebuild /p:Configuration=%1 /p:Platform=%2 /p:PlatformToolset=%PLATFORM_TOOLSET% /p:VCToolsVersion=%VCTOOLS%
if errorlevel 1 (
	echo ERROR: MSBuild failed for %1 ^| %2.
	exit /b 1
)
if not exist "%SYMSLIB_ROOT%\lib\%2\%1\SymsLib.lib" (
	echo ERROR: Expected "%SYMSLIB_ROOT%\lib\%2\%1\SymsLib.lib" was not produced.
	exit /b 1
)
exit /b 0

REM Opens a library for edit and checks the result by asking Perforce whether the file is now open
:OpenForEdit
call :P4 edit -c %P4_CHANGELIST% "%~1" || exit /b 1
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
