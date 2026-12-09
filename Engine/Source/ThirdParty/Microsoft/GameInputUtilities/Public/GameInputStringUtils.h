// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "GameInputBaseIncludes.h"
#include "GameInputHaptics.h"
#include "GameInputTouch.h"

// These helpers are intentionally header-only: each consumer compiles them against its own
// platform's GameInput header (GDK "v0" or NuGet "v3", depending on the platform), and GameInputUtilities
// keeps no shim-including .cpp of its own, so it can safely sit beside TUs that include a raw
// versioned header (GameInputSynchronization.cpp, GameInputTouch.cpp, GameInputHaptics.cpp).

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

		// GameInputDeviceHapticInfoReady is not in the GDK "v0" header, so name the bit through the haptics shim constant
		UE_GAMEINPUT_DEVICE_STATUS_STRING(HapticInfoReadyDeviceStatusV3, TEXT("HapticInfoReady"));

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

	inline FString LexToString(REFIID Iid)
	{
		// Registry format, e.g. {20EFC1C7-5D9A-43BA-B26F-B807FA48609C}: 38 chars plus null terminator
		WIDECHAR Buffer[40] = {};
		return (::StringFromGUID2(Iid, Buffer, UE_ARRAY_COUNT(Buffer)) > 0) ? FString(Buffer) : FString();
	}

	/**
	 * Describes the GameInput API version this translation unit was compiled against and the IID
	 * its GameInputCreate requests, e.g. "compiled against API v3 (requested IID {20EFC1C7-...})".
	 */
	inline FString GetCompiledGameInputVersionString()
	{
		return FString::Printf(TEXT("compiled against API v%d (requested IID %ls)"), GAMEINPUT_API_VERSION, *LexToString(__uuidof(IGameInput)));
	}

	/**
	 * Describes a created GameInput runtime object: the version compiled against plus which
	 * interface versions the runtime actually implements.
	 */
	inline FString GetGameInputVersionInUseString(IGameInput* GameInput)
	{
		if (GameInput == nullptr)
		{
			return TEXT("no IGameInput interface");
		}

		struct FVersionedInterfaceId
		{
			int32 Version;
			IID Iid;
		};

		// IIDs of every released IGameInput version, from the NuGet package's versioned headers
		// (MicrosoftGameInput/v0|v1|v2/GameInput.h)
		static const FVersionedInterfaceId KnownVersions[] =
		{
			{ 0, { 0x11be2a7e, 0x4254, 0x445a, { 0x9c, 0x09, 0xff, 0xc4, 0x0f, 0x00, 0x69, 0x18 } } },
			{ 1, { 0x40ffb7e4, 0x6150, 0x407a, { 0xb4, 0x39, 0x13, 0x2b, 0xad, 0xc0, 0x8d, 0x2d } } },
			{ 2, { 0xbbaa66d2, 0x837a, 0x40f7, { 0xa3, 0x03, 0x91, 0x7d, 0x50, 0x09, 0x55, 0xf4 } } },
			{ 3, { 0x20efc1c7, 0x5d9a, 0x43ba, { 0xb2, 0x6f, 0xb8, 0x07, 0xfa, 0x48, 0x60, 0x9c } } },
		};

		int32 HighestSupportedVersion = INDEX_NONE;
		FString SupportedVersions;
		for (const FVersionedInterfaceId& KnownVersion : KnownVersions)
		{
			void* VersionedInterface = nullptr;
			if (SUCCEEDED(GameInput->QueryInterface(KnownVersion.Iid, &VersionedInterface)) && VersionedInterface != nullptr)
			{
				static_cast<IUnknown*>(VersionedInterface)->Release();
				HighestSupportedVersion = KnownVersion.Version;
				SupportedVersions += FString::Printf(TEXT("v%d|"), KnownVersion.Version);
			}
		}
		SupportedVersions.RemoveFromEnd(TEXT("|"));

		return FString::Printf(TEXT("%ls, runtime supports [%ls], highest available v%d"),
			*GetCompiledGameInputVersionString(), *SupportedVersions, HighestSupportedVersion);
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