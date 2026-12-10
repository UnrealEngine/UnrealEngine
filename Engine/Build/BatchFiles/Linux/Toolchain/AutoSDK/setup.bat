@echo off
rem Copyright Epic Games, Inc. All Rights Reserved.
rem Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

rem AutoSDK install hook for the Windows-hosted Linux cross toolchain.
rem
rem The depot carries this toolchain as an installer rather than as an unpacked
rem tree. The sysroot holds 16 pairs of headers whose names differ only in case,
rem all of them under usr/include/linux/netfilter*, and a case-insensitive depot
rem can store only one of each pair. This hook runs the installer into the
rem directory an unpacked tree would have occupied, so the toolchain still lives
rem at <autoSDKRoot>\<version>\<triple>\... as far as anything downstream of
rem AutoSDK can tell.
rem
rem %1 is the desired AutoSDK level (BUILD/PACKAGE/RUN/FULL), which this hook
rem deliberately ignores. A compiler is all or nothing, so there is no useful
rem partial install.

setlocal enableextensions

rem %~dp0 keeps its trailing backslash; NSIS /D= will not accept one.
set ToolchainDir=%~dp0
set ToolchainRoot=%ToolchainDir:~0,-1%
for %%i in ("%ToolchainRoot%") do set ToolchainVersion=%%~nxi

set Installer=%ToolchainDir%%ToolchainVersion%.exe
if not exist "%Installer%" (
  echo ERROR: toolchain installer not found at "%Installer%"
  exit /b 1
)

rem Mark the per-target directories case sensitive before anything is written
rem into them. Windows inherits the flag only into directories created after
rem their parent was marked, so a tree that already exists cannot be repaired.
rem The flag cannot go on %ToolchainDir% either, because fsutil refuses a
rem directory that is not empty and this one holds these scripts and the
rem installer. Skipping this step silently halves the 16 colliding header pairs.
rem
rem The two triples are written out rather than discovered, because the
rem toolchain ships exactly these two and LINUX_ROOT below names one of them
rem directly.
for %%t in (x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi) do (
  if not exist "%ToolchainDir%%%t" mkdir "%ToolchainDir%%%t"
  fsutil file setCaseSensitiveInfo "%ToolchainDir%%%t" enable >nul 2>&1
  if errorlevel 1 echo WARNING: could not mark "%ToolchainDir%%%t" case sensitive. Headers differing only in case will be missing.
)

rem start /wait is needed because the installer is a GUI-subsystem binary.
rem /NOENV suppresses the installer's machine-wide LINUX_MULTIARCH_ROOT, which
rem serves licensees installing by hand. AutoSDK owns the environment through
rem OutputEnvVars.txt below, and a machine-wide value would outlive AutoSDK and
rem become last-install-wins across versions. /D= must come last and must not be
rem quoted, even when the path contains spaces.
echo Installing %ToolchainVersion% into "%ToolchainRoot%"
start /wait "" "%Installer%" /S /NOENV /D=%ToolchainRoot%
if errorlevel 1 (
  echo ERROR: installer returned a failure for %ToolchainVersion%
  exit /b 1
)

rem The framework only checks that OutputEnvVars.txt appeared, so verify the
rem payload landed as well. A silent partial install would otherwise surface
rem much later as a confusing compile error.
if not exist "%ToolchainDir%ToolchainVersion.txt" (
  echo ERROR: installer finished but "%ToolchainDir%ToolchainVersion.txt" is missing
  exit /b 1
)

rem OutputEnvVars.txt belongs at the platform root, one level up, which is where
rem HasRequiredAutoSDKInstalled looks for it and where
rem SetupEnvironmentFromAutoSDK reads it. The copy beside the toolchain is there
rem for branches that expect it in that location.
set OutputEnvVarsFolder=%ToolchainDir%..\
del "%ToolchainDir%OutputEnvVars.txt" >nul 2>&1
del "%OutputEnvVarsFolder%OutputEnvVars.txt" >nul 2>&1

rem LINUX_ROOT names the x64 triple directly and is read by consumers that
rem predate multiarch support. LINUX_MULTIARCH_ROOT names the toolchain root and
rem takes precedence wherever both are understood.
echo LINUX_ROOT=%ToolchainDir%x86_64-unknown-linux-gnu>"%OutputEnvVarsFolder%OutputEnvVars.txt"
echo LINUX_MULTIARCH_ROOT=%ToolchainDir%>>"%OutputEnvVarsFolder%OutputEnvVars.txt"

copy "%OutputEnvVarsFolder%OutputEnvVars.txt" "%ToolchainDir%OutputEnvVars.txt" >nul

rem Check what was written rather than trusting the writes, because echo does
rem not reliably report a failed redirection. AutoSDK accepts the root file's
rem presence alone as a successful install, so a partial one must not survive.
set EnvWriteFailed=
for %%f in ("%OutputEnvVarsFolder%OutputEnvVars.txt" "%ToolchainDir%OutputEnvVars.txt") do (
  findstr /b /c:"LINUX_ROOT=" %%f >nul 2>&1 || set EnvWriteFailed=1
  findstr /b /c:"LINUX_MULTIARCH_ROOT=" %%f >nul 2>&1 || set EnvWriteFailed=1
)
if defined EnvWriteFailed (
  del "%ToolchainDir%OutputEnvVars.txt" >nul 2>&1
  del "%OutputEnvVarsFolder%OutputEnvVars.txt" >nul 2>&1
  echo ERROR: could not write OutputEnvVars.txt for %ToolchainVersion%
  exit /b 1
)

echo %ToolchainVersion% installed.
endlocal
exit /b 0
