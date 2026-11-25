@echo off
rem Cooks the global shaders MinimalLaunchTest draws with. Needs a built editor and ShaderCompileWorker.
rem Usage: CookGlobalShaders.bat [project file]. The project is needed when the editor is built for one.
setlocal
set ENGINE=%~dp0..\..\..
set OUT=%ENGINE%\Saved\CookGlobalShaders\Windows\Engine
if not "%~1"=="" set OUT=%~dp1Saved\CookGlobalShaders\Windows\Engine

"%ENGINE%\Binaries\Win64\UnrealEditor-Cmd.exe" %1 -run=CookGlobalShaders -platform=Windows -unattended || exit /b 1

rem Only a game reads the override file, so it does not disturb the editor.
copy /y "%OUT%\GlobalShaderCache-PCD3D_SM5.bin" "%ENGINE%\OverrideGlobalShaderCache-PCD3D_SM5.bin"
