@echo off
setlocal
set "MenuPath=SubmitTool"
if exist "%~dp0P4VId.txt" set /p MenuPath=<"%~dp0P4VId.txt"
if /I "%~1" == "--uninstall" goto uninstall
call "%~dp0P4vCustomInstaller/P4vCustomToolInstaller.exe" --toolpath "%~dp0/Windows/Engine/Binaries/Win64/SubmitTool.bat" --arguments "-server $p -user $u -client $c -root-dir \\\"$r\\\" -cl %%%%p" --menupath "%MenuPath%"
exit /b %errorlevel%

:uninstall
call "%~dp0P4vCustomInstaller/P4vCustomToolInstaller.exe" --disable --menupath "%MenuPath%"
exit /b %errorlevel%
