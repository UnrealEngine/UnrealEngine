// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "GameInputBaseIncludes.h"
#include "GameInputTouch.h"

// These helpers are intentionally header-only: each consumer compiles them against its own
// platform's GameInput header (GDK "v0" on Xbox, NuGet "v3" on Windows), and GameInputUtilities
// keeps no shim-including .cpp of its own, so its unity blob can safely contain TUs that include
// the raw v0 header (GameInputSynchronization.cpp, GameInputTouch.cpp).

namespace UE::GameInput
{
	inline FString LexToString(GameInputDeviceStatus DeviceStatus)
	{
		if (DeviceStatus == GameInputDeviceNoStatus)
		{
			return TEXT("NoStatus");
		}
		else if (DeviceStatus == GameInputDeviceAnyStatus)
		{
			return TEXT("Any");
		}

		FString Result = TEXT("");
#define UE_GAMEINPUT_DEVICE_STATUS_STRING(StatusFlag,DisplayName) if( DeviceStatus & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceConnected, TEXT("Connected"));

		// GameInputDeviceHapticInfoReady only exists in the v2+ headers
#if GAMEINPUT_API_VERSION >= 2
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceHapticInfoReady, TEXT("HapticInfoReady"));
#endif

#if UE_GAMEINPUT_SUPPORTS_DEVICE_STATUS
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceInputEnabled, TEXT("InputEnabled"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceOutputEnabled, TEXT("OutputEnabled"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceRawIoEnabled, TEXT("RawIoEnabled"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceAudioCapture, TEXT("AudioCapture"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceAudioRender, TEXT("AudioRender"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceSynchronized, TEXT("Synchronized"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceWireless, TEXT("Wireless"));
		UE_GAMEINPUT_DEVICE_STATUS_STRING(GameInputDeviceUserIdle, TEXT("UserIdle"));
#endif
#undef UE_GAMEINPUT_DEVICE_STATUS_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}

	inline FString LexToString(GameInputKind InputKind)
	{
		if (InputKind == GameInputKindUnknown)
		{
			return TEXT("Unknown");
		}

		FString Result = TEXT("");
#define UE_GAMEINPUT_INPUT_KIND_STRING(StatusFlag, DisplayName) if( InputKind & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
#if UE_GAMEINPUT_SUPPORTS_RAW
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindRawDeviceReport, TEXT("RawDeviceReport"));
#endif
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindControllerAxis, TEXT("ControllerAxis"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindControllerButton, TEXT("ControllerButton"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindControllerSwitch, TEXT("ControllerSwitch"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindController, TEXT("Controller"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindKeyboard, TEXT("Keyboard"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindMouse, TEXT("Mouse"));
#if UE_GAMEINPUT_SUPPORTS_SENSORS
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindSensors, TEXT("Sensors"));
#endif
		// Touch and motion exist only in the GDK "v0" header; the version-agnostic values let every
		// header version still name them (readings taken through the "v0" interface report these bits).
		UE_GAMEINPUT_INPUT_KIND_STRING(TouchReadingKindV0, TEXT("Touch"));
		UE_GAMEINPUT_INPUT_KIND_STRING(MotionReadingKindV0, TEXT("Motion"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindArcadeStick, TEXT("ArcadeStick"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindFlightStick, TEXT("FlightStick"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindGamepad, TEXT("Gamepad"));
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindRacingWheel, TEXT("RacingWheel"));
#if GAMEINPUT_API_VERSION < 3
		UE_GAMEINPUT_INPUT_KIND_STRING(GameInputKindUiNavigation, TEXT("UiNavigation"));
#endif
#undef UE_GAMEINPUT_INPUT_KIND_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}

	inline FString LexToString(GameInputSwitchPosition SwitchPos)
	{
		switch(SwitchPos)
		{
		case GameInputSwitchCenter: return TEXT("SwitchCenter");
		case GameInputSwitchUp: return TEXT("SwitchUp");
		case GameInputSwitchUpRight: return TEXT("SwitchUpRight");
		case GameInputSwitchRight: return TEXT("SwitchRight");
		case GameInputSwitchDownRight: return TEXT("SwitchDownRight");
		case GameInputSwitchDown: return TEXT("SwitchDown");
		case GameInputSwitchDownLeft: return TEXT("SwitchDownLeft");
		case GameInputSwitchLeft: return TEXT("SwitchLeft");
		case GameInputSwitchUpLeft: return TEXT("SwitchUpLeft");
		}

		return TEXT("Unknown Switch Position");
	}

	inline FString LexToString(const APP_LOCAL_DEVICE_ID& DeviceId)
	{
		return BytesToHex(DeviceId.value, APP_LOCAL_DEVICE_ID_SIZE);
	}

#if UE_GAMEINPUT_SUPPORTS_SENSORS
	inline FString LexToString(GameInputSensorsKind InputKind)
	{
		if (InputKind == GameInputSensorsNone)
		{
			return TEXT("None");
		}

		FString Result = TEXT("");
#define UE_GAMEINPUT_SENSORS_KIND_STRING(StatusFlag, DisplayName) if( InputKind & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
		UE_GAMEINPUT_SENSORS_KIND_STRING(GameInputSensorsAccelerometer, TEXT("Accelerometer"));
		UE_GAMEINPUT_SENSORS_KIND_STRING(GameInputSensorsGyrometer, TEXT("Gyrometer"));
		UE_GAMEINPUT_SENSORS_KIND_STRING(GameInputSensorsCompass, TEXT("Compass"));
		UE_GAMEINPUT_SENSORS_KIND_STRING(GameInputSensorsOrientation, TEXT("Orientation"));
#undef UE_GAMEINPUT_SENSORS_KIND_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}

	inline FString LexToString(GameInputSensorAccuracy InputKind)
	{
		if (InputKind == GameInputSensorAccuracyUnknown)
		{
			return TEXT("Unknown");
		}

		FString Result = TEXT("");
#define UE_GAMEINPUT_SENSOR_ACCURACY_STRING(StatusFlag, DisplayName) if( InputKind & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
		UE_GAMEINPUT_SENSOR_ACCURACY_STRING(GameInputSensorAccuracyUnreliable, TEXT("Unreliable"));
		UE_GAMEINPUT_SENSOR_ACCURACY_STRING(GameInputSensorAccuracyApproximate, TEXT("Approximate"));
		UE_GAMEINPUT_SENSOR_ACCURACY_STRING(GameInputSensorAccuracyHigh, TEXT("High"));
#undef UE_GAMEINPUT_SENSOR_ACCURACY_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}
#endif	// #if UE_GAMEINPUT_SUPPORTS_SENSORS
}
