@echo off
IF NOT DEFINED DOCKER_EXECUTABLE (SET DOCKER_EXECUTABLE=docker)

rem The Linux lore CLI lives outside the build context, so build from a temporary context (never committed)
rem The Linux CLI that building LoreDriver copies to its output. LORE_CLI overrides it.
IF NOT DEFINED LORE_CLI (
	FOR /D %%C IN ("%~dp0..\..\Horde\Drivers\LoreDriver\bin\*") DO FOR /D %%F IN ("%%C\*") DO IF EXIST "%%F\Tools\linux-x64\lore" SET "LORE_CLI=%%F\Tools\linux-x64\lore"
)
IF NOT DEFINED LORE_CLI (
	echo Linux lore CLI not found. Build LoreDriver, or set LORE_CLI to a Linux lore binary.
	exit /b 1
)
IF NOT EXIST "%LORE_CLI%" (
	echo Linux lore CLI not found at %LORE_CLI%
	exit /b 1
)

set TAG=lore-fixture
set CONTEXT=%TEMP%\lore-fixture-context
rmdir /s /q "%CONTEXT%" 2>nul
mkdir "%CONTEXT%"
copy /y "%~dp0Dockerfile" "%CONTEXT%" >nul
copy /y "%~dp0setup.sh" "%CONTEXT%" >nul
copy /y "%~dp0entrypoint.sh" "%CONTEXT%" >nul
copy /y "%LORE_CLI%" "%CONTEXT%\lore" >nul

rem The server image is public. If a pull is needed and fails with "denied", pull with an empty --config dir.
%DOCKER_EXECUTABLE% build --tag %TAG% "%CONTEXT%"
IF ERRORLEVEL 1 (
	rmdir /s /q "%CONTEXT%"
	exit /b 1
)
rmdir /s /q "%CONTEXT%"

%DOCKER_EXECUTABLE% rm -f lore-fixture 2>nul
rem Usage: start.bat [-d]   (-d runs detached in the background as container "lore-fixture")
IF "%~1"=="-d" (
	%DOCKER_EXECUTABLE% run -d --name lore-fixture --publish 41337:41337/tcp --publish 41337:41337/udp --publish 41339:41339 %TAG%
) ELSE (
	%DOCKER_EXECUTABLE% run -it --rm --name lore-fixture --publish 41337:41337/tcp --publish 41337:41337/udp --publish 41339:41339 %TAG%
)
