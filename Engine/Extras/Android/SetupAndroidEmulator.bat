@echo off
setlocal ENABLEEXTENSIONS ENABLEDELAYEDEXPANSION
rem An inherited ERRORLEVEL variable would shadow the exit code of the last command
set ERRORLEVEL=

set AVD_DEVICE=%1
set DEVICE_API_VERSION=%2
set DEVICE_DATA_SIZE=%3
set DEVICE_RAM_SIZE=%4

if "%5" equ "-noninteractive" (
	set PAUSE=
) else (
	set PAUSE=pause
)

rem hardcoded versions for compatibility with non-Turnkey manual running
if "%AVD_DEVICE%" equ "" set AVD_DEVICE=pixel_6
if "%DEVICE_API_VERSION%" equ "" set DEVICE_API_VERSION=36
if "%DEVICE_DATA_SIZE%" equ "" set DEVICE_DATA_SIZE=48G
if "%DEVICE_RAM_SIZE%" equ "" set DEVICE_RAM_SIZE=6144

if not exist "%ANDROID_HOME%" (
	echo Android SDK not found at: "%ANDROID_HOME%"
	echo Unable to locate local Android SDK location. Did you run Android Studio after installing?
	echo If Android Studio is installed, please run again with SDK path as parameter, otherwise download Android Studio 2022.2.1 from https://developer.android.com/studio/archive
	%PAUSE%
	exit /b 1
)

rem A trailing backslash, as the AutoSDK writes it, would escape the closing quote of the --sdk argument. A drive root keeps it, and the argument uses a forward slash there.
if "%ANDROID_HOME:~-1%"=="\" if not "%ANDROID_HOME:~-2,1%"==":" set "ANDROID_HOME=%ANDROID_HOME:~0,-1%"
set "SDK_ARG=%ANDROID_HOME%"
if "%SDK_ARG:~-1%"=="\" set "SDK_ARG=%SDK_ARG:~0,-1%/"
echo Android Studio SDK Path: %ANDROID_HOME%

rem The Android CLI installs the emulator and system image. Older cmdline-tools, such as those in the AutoSDK, only have sdkmanager, which installs the same packages.
set CMDLINETOOLS_PATH=%ANDROID_HOME%\cmdline-tools\latest\bin
set ANDROIDCLI=%CMDLINETOOLS_PATH%\android.exe
set SDKMANAGER=%CMDLINETOOLS_PATH%\sdkmanager.bat
if not exist "%ANDROIDCLI%" if not exist "%SDKMANAGER%" (
	echo Unable to locate the Android CLI or sdkmanager in "%CMDLINETOOLS_PATH%". Run SetupAndroid.bat first, or install cmdline-tools from Android Studio.
	%PAUSE%
	exit /b 2
)

if /i "%PROCESSOR_ARCHITECTURE%" equ "AMD64" (
	set ABI=x86_64
) else if /i "%PROCESSOR_ARCHITECTURE%" equ "ARM64" (
	set ABI=arm64-v8a
) else (
	echo Unsupported architecture %PROCESSOR_ARCHITECTURE%.
	%PAUSE%
	exit /b 3
)

set AVD_TAG=google_apis_playstore
rem sdkmanager and avdmanager take the semicolon form of the package path, the Android CLI the slash form
set AVD_PACKAGE=system-images^;android-%DEVICE_API_VERSION%^;%AVD_TAG%^;%ABI%
set AVD_PACKAGE_CLI=system-images/android-%DEVICE_API_VERSION%/%AVD_TAG%/%ABI%

if exist "%ANDROIDCLI%" (
	call "%ANDROIDCLI%" --sdk="%SDK_ARG%" sdk install emulator "%AVD_PACKAGE_CLI%"
) else (
	call "%SDKMANAGER%" "emulator" "%AVD_PACKAGE%"
)
if /i "%ERRORLEVEL%" neq "0" (
	echo Update failed ^(exit code %ERRORLEVEL%^). Please check the Android Studio install.
	%PAUSE%
	exit /b 4
)

set EMULATOR_PATH=%ANDROID_HOME%\emulator
if not exist "%EMULATOR_PATH%" (
	echo Update failed. Did you accept the license agreement?
	%PAUSE%
	exit /b 5
)

set DEVICE_NAME=UE_%AVD_DEVICE%_API_%DEVICE_API_VERSION%

for /f "tokens=*" %%G in ('call "%EMULATOR_PATH%\emulator.exe" -list-avds') do (
	if "%%G" equ "%DEVICE_NAME%" (
		echo Android virtual device %DEVICE_NAME% already exists...creation skipped.
		goto :DONE
	)
)

call "%CMDLINETOOLS_PATH%\avdmanager.bat" create avd -n "%DEVICE_NAME%" -k "%AVD_PACKAGE%" -g "%AVD_TAG%" -b "%ABI%" -d "%AVD_DEVICE%" -f || (
	echo Android virtual device %DEVICE_NAME% creation failed.
	%PAUSE%
	exit /b 6
)

echo Android virtual device %DEVICE_NAME% created.

if "%ANDROID_USER_HOME%" equ "" set ANDROID_USER_HOME=%USERPROFILE%\.android
if "%ANDROID_EMULATOR_HOME%" equ "" set ANDROID_EMULATOR_HOME=%ANDROID_USER_HOME%
if "%ANDROID_AVD_HOME%" equ "" set ANDROID_AVD_HOME=%ANDROID_EMULATOR_HOME%\avd

set DEVICE_PATH=%ANDROID_AVD_HOME%\%DEVICE_NAME%.avd
set DEVICE_CONFIG=config.ini
set DEVICE_CONFIG_PATH=%DEVICE_PATH%\%DEVICE_CONFIG%
set DEVICE_TEMP_CONFIG_PATH=%DEVICE_CONFIG_PATH%.tmp

(echo AvdId=%DEVICE_NAME%& echo avd.ini.displayname=%DEVICE_NAME:_= %) > "%DEVICE_TEMP_CONFIG_PATH%"

for /f "usebackq tokens=1* delims=\=" %%G in ("%DEVICE_CONFIG_PATH%") do (
	(if "%%G" equ "PlayStore.enabled" (
		echo %%G=yes
	) else if "%%G" equ "disk.dataPartition.size" (
		echo %%G=%DEVICE_DATA_SIZE%
	) else if "%%G" equ "hw.gpu.enabled" (
		echo %%G=yes
	) else if "%%G" equ "hw.initialOrientation" (
		echo %%G=landscape
	) else if "%%G" equ "hw.keyboard" (
		echo %%G=yes
	) else if "%%G" equ "hw.ramSize" (
		echo %%G=%DEVICE_RAM_SIZE%
	) else (
		echo %%G=%%H
	)) >> "%DEVICE_TEMP_CONFIG_PATH%"
)

move /y "%DEVICE_TEMP_CONFIG_PATH%" "%DEVICE_CONFIG_PATH%" || (
	echo Android virtual device %DEVICE_NAME% %DEVICE_CONFIG% update failed.
	%PAUSE%
	exit /b 7
)

:DONE
echo Success^^!
%PAUSE%
exit /b 0
