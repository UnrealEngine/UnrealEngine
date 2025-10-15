// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameInputUtils.h"

#include "GameInputDeveloperSettings.h"
#include "Misc/Paths.h"

#if GAME_INPUT_SUPPORT

namespace UE::GameInput
{
#if GAME_INPUT_SUPPORT
	////////////////////////////////////////////////////////
	// TODO: Some of these types should be moved out of Bootstrap and made available soon via the following header:	
	// #include "Windows/WindowsRedistributableValidation.h"
	// #jira UE-348535
	
#pragma region
	/**
	 * Visual C++ redistributable version information.
	 */
	struct VersionInfo
	{
		constexpr VersionInfo() = default;
	
		constexpr VersionInfo(unsigned long InMajor, unsigned long InMinor, unsigned long InBld, unsigned long InRbld)
			: Major(InMajor)
			, Minor(InMinor)
			, Bld(InBld)
			, Rbld(InRbld)
		{}
		constexpr VersionInfo(unsigned long long InVersion)
			: Major((InVersion >> 48) & 0xffff)
			, Minor((InVersion >> 32) & 0xffff)
			, Bld((InVersion >> 16) & 0xffff)
			, Rbld((InVersion >> 0) & 0xffff)
		{ }
		unsigned long Major = 0;
		unsigned long Minor = 0;
		unsigned long Bld = 0;
		unsigned long Rbld = 0;
	};
	
	/** Valid if the specified version is greater or equal than the minimum version. */
	static bool IsVersionValid(const VersionInfo& Version, const VersionInfo& MinVersion)
	{
		if (Version.Major > MinVersion.Major) return true;
		if (Version.Major == MinVersion.Major && Version.Minor > MinVersion.Minor) return true;
		if (Version.Major == MinVersion.Major && Version.Minor == MinVersion.Minor && Version.Bld > MinVersion.Bld) return true;
		if (Version.Major == MinVersion.Major && Version.Minor == MinVersion.Minor && Version.Bld == MinVersion.Bld && Version.Rbld >= MinVersion.Rbld) return true;
		return false;
	}

#pragma endregion
	// End of copying from the pending CL
	//////////////////////////////////////////////////////
#endif
	
	bool HasValidVersionOfGameInput()
	{
#if PLATFORM_WINDOWS
		static constexpr VersionInfo MinGameInputRedistVersion = { 3, 0, 26100, 6154 };
		
		auto IsDllVersionValid = [](const TCHAR* ExecDirectory, const TCHAR* Name, const VersionInfo& MinRedistVersion) -> bool
			{
				const FString FilePath = FPaths::Combine(ExecDirectory, Name);
				if (!FilePath.IsEmpty())
				{
					const uint64 FileVersion = FWindowsPlatformMisc::GetFileVersion(FilePath);
					if (FileVersion != 0)
					{
						const VersionInfo CurrentVersionInfo { FileVersion };
						return IsVersionValid(CurrentVersionInfo, MinRedistVersion);
					}
				}
				return false;
			};

		// Reproducing verifications done in BootstrapPackagedGame.cpp
		bool bHasValidRedistInputDLL = false;
		
		const FString SystemRoot = FWindowsPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot"));
		const FString System32Path = FPaths::Combine(SystemRoot, TEXT("system32"));

		// Check GameInputRedist.dll
		if (IsDllVersionValid(*System32Path, TEXT("GameInputRedist.dll"), MinGameInputRedistVersion) ||
			IsDllVersionValid(nullptr, TEXT("GameInputRedist.dll"), MinGameInputRedistVersion))
		{
			bHasValidRedistInputDLL = true;
		}
		
		return bHasValidRedistInputDLL;
#else
		return true;
#endif
	}

	FString LexToString(IGameInputDevice* Device)
	{
		FString Result = TEXT("<invalid device>");

		if (Device)
		{
			const GameInputDeviceInfo* Info = UE::GameInput::GetDeviceInfo(Device);
			const bool bIsVirtualDevice = Info->deviceFamily == GameInputFamilyVirtual;

#if GAMEINPUT_API_VERSION <= 0
			const FString DeviceDisplayName =
				Info->displayName ?
				FString::Printf(TEXT("%.*hs"), Info->displayName->sizeInBytes, Info->displayName->data) :
				TEXT("Unknown");
#else
			const FString DeviceDisplayName =
				Info->displayName ?
				FString::Printf(TEXT("%s"), ANSI_TO_TCHAR(Info->displayName)) :
				TEXT("Unknown");
#endif

			// If we have a custom device setup for this, print that name too
			const UGameInputDeveloperSettings* Settings = GetDefault<UGameInputDeveloperSettings>();

			const FGameInputDeviceConfiguration* CustomDeviceConfig = Settings->FindDeviceConfiguration(Info);
			const FString CustomHardwareId =
				CustomDeviceConfig ?
				FString::Printf(TEXT("(%s)"), *CustomDeviceConfig->OverriddenHardwareDeviceId) :
				TEXT("");
			
			Result = FString::Printf(TEXT("%p   DeviceName: %s %s %s ProdId: %04x (%u) VendId: %04x (%u)"),
				Device, 
				*DeviceDisplayName,
				bIsVirtualDevice ? TEXT("(virtual)") : TEXT(""),
				*CustomHardwareId,
				Info->productId, (uint32)Info->productId,
				Info->vendorId, (uint32)Info->vendorId);
		}

		return Result;
	}
	
	FString LexToString(GameInputDeviceStatus DeviceStatus)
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
#define DEVICE_STATUS(StatusFlag,DisplayName) if( DeviceStatus & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
		DEVICE_STATUS(GameInputDeviceConnected, TEXT("Connected"));
#if UE_GAMEINPUT_SUPPORTS_DEVICE_STATUS
		DEVICE_STATUS(GameInputDeviceInputEnabled, TEXT("InputEnabled"));
		DEVICE_STATUS(GameInputDeviceOutputEnabled, TEXT("OutputEnabled"));
		DEVICE_STATUS(GameInputDeviceRawIoEnabled, TEXT("RawIoEnabled"));
		DEVICE_STATUS(GameInputDeviceAudioCapture, TEXT("AudioCapture"));
		DEVICE_STATUS(GameInputDeviceAudioRender, TEXT("AudioRender"));
		DEVICE_STATUS(GameInputDeviceSynchronized, TEXT("Synchronized"));
		DEVICE_STATUS(GameInputDeviceWireless, TEXT("Wireless"));
		DEVICE_STATUS(GameInputDeviceUserIdle, TEXT("UserIdle"));
#endif
#undef DEVICE_STATUS

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}
	
	FString LexToString(GameInputKind InputKind)
	{
		if (InputKind == GameInputKindUnknown)
		{
			return TEXT("Unknown");
		}

		FString Result = TEXT("");
#define INPUT_KIND_STRING(StatusFlag, DisplayName) if( InputKind & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
#if UE_GAMEINPUT_SUPPORTS_RAW
		INPUT_KIND_STRING(GameInputKindRawDeviceReport, TEXT("RawDeviceReport"));
#endif
		INPUT_KIND_STRING(GameInputKindControllerAxis, TEXT("ControllerAxis"));
		INPUT_KIND_STRING(GameInputKindControllerButton, TEXT("ControllerButton"));
		INPUT_KIND_STRING(GameInputKindControllerSwitch, TEXT("ControllerSwitch"));
		INPUT_KIND_STRING(GameInputKindController, TEXT("Controller"));
		INPUT_KIND_STRING(GameInputKindKeyboard, TEXT("Keyboard"));
		INPUT_KIND_STRING(GameInputKindMouse, TEXT("Mouse"));
#if UE_GAMEINPUT_SUPPORTS_SENSORS
		INPUT_KIND_STRING(GameInputKindSensors, TEXT("Sensors"));
#endif
#if UE_GAMEINPUT_SUPPORTS_TOUCH
		INPUT_KIND_STRING(GameInputKindTouch, TEXT("Touch"));
		INPUT_KIND_STRING(GameInputKindMotion, TEXT("Motion"));
#endif
		INPUT_KIND_STRING(GameInputKindArcadeStick, TEXT("ArcadeStick"));
		INPUT_KIND_STRING(GameInputKindFlightStick, TEXT("FlightStick"));
		INPUT_KIND_STRING(GameInputKindGamepad, TEXT("Gamepad"));
		INPUT_KIND_STRING(GameInputKindRacingWheel, TEXT("RacingWheel"));
#if GAMEINPUT_API_VERSION < 3
		INPUT_KIND_STRING(GameInputKindUiNavigation, TEXT("UiNavigation"));
#endif
#undef INPUT_KIND_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}

	FString LexToString(GameInputSwitchPosition SwitchPos)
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

	FString LexToString(const APP_LOCAL_DEVICE_ID& DeviceId)
	{
		return BytesToHex(DeviceId.value, APP_LOCAL_DEVICE_ID_SIZE);
	}

#if UE_GAMEINPUT_SUPPORTS_SENSORS
	FString LexToString(GameInputSensorsKind InputKind)
	{
		if (InputKind == GameInputSensorsNone)
		{
			return TEXT("None");
		}

		FString Result = TEXT("");
#define INPUT_KIND_STRING(StatusFlag, DisplayName) if( InputKind & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
		INPUT_KIND_STRING(GameInputSensorsAccelerometer, TEXT("Accelerometer"));
		INPUT_KIND_STRING(GameInputSensorsGyrometer, TEXT("Gyrometer"));
		INPUT_KIND_STRING(GameInputSensorsCompass, TEXT("Compass"));
		INPUT_KIND_STRING(GameInputSensorsOrientation, TEXT("Orientation"));
#undef INPUT_KIND_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}

	FString LexToString(GameInputSensorAccuracy InputKind)
	{
		if (InputKind == GameInputSensorAccuracyUnknown)
		{
			return TEXT("Unknown");
		}

		FString Result = TEXT("");
#define INPUT_KIND_STRING(StatusFlag, DisplayName) if( InputKind & StatusFlag ) Result += (FString(DisplayName) + TEXT("|"));
		INPUT_KIND_STRING(GameInputSensorAccuracyUnreliable, TEXT("Unreliable"));
		INPUT_KIND_STRING(GameInputSensorAccuracyApproximate, TEXT("Approximate"));
		INPUT_KIND_STRING(GameInputSensorAccuracyHigh, TEXT("High"));
#undef INPUT_KIND_STRING

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}
#endif	// #if UE_GAMEINPUT_SUPPORTS_SENSORS
	
	EInputDeviceConnectionState DeviceStateToConnectionState(GameInputDeviceStatus InCurrentStatus, GameInputDeviceStatus InPreviousStatus)
	{
		InCurrentStatus = InCurrentStatus & GameInputDeviceConnected;
		InPreviousStatus = InPreviousStatus & GameInputDeviceConnected;

		// If the current status has changed to connected, or the previous and current status are connected, then respond as such
		// The current and previous state may both respond as connected upon Application boot
		if ((InCurrentStatus > InPreviousStatus) || (InCurrentStatus && InPreviousStatus))
		{
			return EInputDeviceConnectionState::Connected;
		}
		else if (InPreviousStatus > InCurrentStatus)
		{
			return EInputDeviceConnectionState::Disconnected;
		}
		else
		{
			// Returned in the case of there being no connection change
			return EInputDeviceConnectionState::Invalid;
		}
	}

	const TCHAR* GetMouseButtonName(EMouseButtons::Type MouseButton)
	{
		switch (MouseButton)
		{
		case EMouseButtons::Left: return TEXT("Left");
		case EMouseButtons::Right: return TEXT("Right");
		case EMouseButtons::Middle: return TEXT("Middle");
		case EMouseButtons::Thumb01: return TEXT("Thumb01");
		case EMouseButtons::Thumb02: return TEXT("Thumb02");
		}
		return TEXT("Invalid");
	}

	bool GameInputButtonToUnrealName(const TMap<uint32, FGamepadKeyNames::Type>& UEButtonMap, uint32 ButtonMask, OUT FGamepadKeyNames::Type& OutKeyName)
	{
		if (const FGamepadKeyNames::Type* Name = UEButtonMap.Find(ButtonMask))
		{
			OutKeyName = *Name;
			return true;
		}

		return false;
	}

	const TMap<GameInputSwitchPosition, TArray<FGamepadKeyNames::Type>>& GetSwitchButtonMap()
	{
		static const TMap<GameInputSwitchPosition, TArray<FGamepadKeyNames::Type>> SwitchButtonMap
		{
			{ GameInputSwitchCenter,			{ } },
			{ GameInputSwitchUp,				{ FGamepadKeyNames::DPadUp } },
			{ GameInputSwitchUpRight,			{ FGamepadKeyNames::DPadUp, FGamepadKeyNames::DPadRight } },
			{ GameInputSwitchRight,				{ FGamepadKeyNames::DPadRight } },
			{ GameInputSwitchDownRight,			{ FGamepadKeyNames::DPadDown, FGamepadKeyNames::DPadRight } },
			{ GameInputSwitchDown,				{ FGamepadKeyNames::DPadDown } },
			{ GameInputSwitchDownLeft,			{ FGamepadKeyNames::DPadDown, FGamepadKeyNames::DPadLeft } },
			{ GameInputSwitchLeft,				{ FGamepadKeyNames::DPadLeft } },
			{ GameInputSwitchUpLeft,			{ FGamepadKeyNames::DPadUp, FGamepadKeyNames::DPadLeft } },
		};
		return SwitchButtonMap;
	}

	const TArray<FGamepadKeyNames::Type>* SwitchPositionToUnrealName(const GameInputSwitchPosition ButtonMask)
	{
		return GetSwitchButtonMap().Find(ButtonMask);
	}

	const GameInputDeviceInfo* GetDeviceInfo(IGameInputDevice* Device)
	{
		if (!Device)
		{
			return nullptr;
		}

		const GameInputDeviceInfo* Info = nullptr;
		
#if GAMEINPUT_API_VERSION >= 1
		Device->GetDeviceInfo(&Info);
#else
		Info = Device->GetDeviceInfo();
#endif

		return Info;
	}
	
}

#endif	// #if GAME_INPUT_SUPPORT
