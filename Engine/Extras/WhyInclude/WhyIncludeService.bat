@echo off
rem Runs WhyIncludeService, an MCP server on stdin/stdout, on the engine's bundled .NET with all arguments passed through.
rem Prints nothing of its own to stdout, which belongs to the MCP client; errors go to stderr.
rem The unreal.json and service-project.json beside this file are the defaults of WHYINCLUDE_PROJECT_OPTIONS and
rem WHYINCLUDE_SERVICE_PROJECT; a set variable or --project-options / --service-project on the command line wins.
setlocal
if not defined WHYINCLUDE_PROJECT_OPTIONS if exist "%~dp0unreal.json" set "WHYINCLUDE_PROJECT_OPTIONS=%~dp0unreal.json"
if not defined WHYINCLUDE_SERVICE_PROJECT if exist "%~dp0service-project.json" set "WHYINCLUDE_SERVICE_PROJECT=%~dp0service-project.json"
set "WHYINCLUDE_ARCH=win-x64"
if /I "%PROCESSOR_ARCHITECTURE%"=="ARM64" set "WHYINCLUDE_ARCH=win-arm64"
set "WHYINCLUDE_DOTNET=%~dp0..\..\Binaries\ThirdParty\DotNet\10.0\%WHYINCLUDE_ARCH%\dotnet.exe"
if not exist "%WHYINCLUDE_DOTNET%" goto NoDotnet
"%WHYINCLUDE_DOTNET%" "%~dp0WhyIncludeService.dll" %*
exit /b %ERRORLEVEL%

:NoDotnet
>&2 echo WhyIncludeService: "%WHYINCLUDE_DOTNET%" does not exist; sync Engine/Binaries/ThirdParty/DotNet
exit /b 1
