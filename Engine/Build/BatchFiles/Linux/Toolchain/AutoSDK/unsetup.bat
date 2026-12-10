@echo off
rem Copyright Epic Games, Inc. All Rights Reserved.
rem Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

rem AutoSDK uninstall hook for the Windows-hosted Linux cross toolchain.
rem
rem The framework runs this for the installed version before installing a
rem different one, so it has to leave the version directory in the state
rem Perforce believes it to be in. These scripts, Version.txt and the installer
rem stay, and everything the install added goes.
rem
rem That is delegated to the installer's own uninstaller, which knows the payload.
rem Its uninstall section removes the installed entries and then does a
rem non-recursive RMDir, so in this directory the depot files simply keep it from
rem being removed.

setlocal enableextensions

set ToolchainDir=%~dp0
set ToolchainRoot=%ToolchainDir:~0,-1%
for %%i in ("%ToolchainRoot%") do set ToolchainVersion=%%~nxi

rem The environment file goes first. If anything below fails, AutoSDK then sees
rem a missing OutputEnvVars.txt and treats the SDK as not installed rather than
rem carrying on with a half-removed toolchain.
del "%ToolchainDir%OutputEnvVars.txt" >nul 2>&1
del "%ToolchainDir%..\OutputEnvVars.txt" >nul 2>&1
for %%f in ("%ToolchainDir%OutputEnvVars.txt" "%ToolchainDir%..\OutputEnvVars.txt") do (
  if exist %%f (
    echo ERROR: could not delete %%f, leaving %ToolchainVersion% installed
    exit /b 1
  )
)

rem _?= makes the uninstaller run in place instead of copying itself to %TEMP%
rem and relaunching, which is what makes it synchronous. Without it the
rem uninstaller returns immediately and AutoSDK starts the next install while
rem files are still being deleted. An uninstaller running in place cannot
rem delete itself, hence the del below. Like /D=, _?= must come last and must
rem not be quoted, which is also why it is kept out of a parenthesised block: a
rem ")" in the path would end the block early.
set HaveUninstaller=
if exist "%ToolchainDir%uninstall.exe" set HaveUninstaller=1
if defined HaveUninstaller echo Uninstalling %ToolchainVersion%
if defined HaveUninstaller start /wait "" "%ToolchainDir%uninstall.exe" /S _?=%ToolchainRoot%
if defined HaveUninstaller if errorlevel 1 (
  echo ERROR: uninstaller returned a failure for %ToolchainVersion%
  exit /b 1
)
if defined HaveUninstaller del "%ToolchainDir%uninstall.exe" >nul 2>&1

rem An install interrupted before the installer wrote uninstall.exe leaves a
rem payload with nothing to remove it, so remove it here. These are the same
rem entries the uninstall section of InstallerScript.nsi deletes.
if not defined HaveUninstaller for %%e in (x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi build) do (
  if exist "%ToolchainDir%%%e" rmdir /s /q "%ToolchainDir%%%e"
)
if not defined HaveUninstaller del "%ToolchainDir%ToolchainVersion.txt" >nul 2>&1

rem Check the result either way. The uninstaller exits successfully even when it
rem could not delete something, a locked file for instance.
for %%e in (x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi build ToolchainVersion.txt uninstall.exe) do (
  if exist "%ToolchainDir%%%e" (
    echo ERROR: "%ToolchainDir%%%e" is still present after uninstalling %ToolchainVersion%
    exit /b 1
  )
)

endlocal
exit /b 0
