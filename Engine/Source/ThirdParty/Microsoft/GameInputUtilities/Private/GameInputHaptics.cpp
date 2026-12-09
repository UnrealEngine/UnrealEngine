// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameInputHaptics.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START

#if PLATFORM_WINDOWS
	// GameInput.h's GameInputDeviceInfo uses APP_LOCAL_DEVICE_ID but does not include its
	// defining header. Pull it in explicitly rather than relying on transitive includes.
	#include <windef.h>
#endif	// PLATFORM_WINDOWS

// The GDK "v0" header defines these HRESULTs as macros, and the "v3" header declares constants with the
// same names. A unity file can include a "v0" shim (GameInputSynchronization.cpp, GameInputTouch.cpp)
// before this one, so hide the macros while the "v3" header is parsed and restore them afterwards.
#pragma push_macro("GAMEINPUT_E_DEVICE_DISCONNECTED")
#pragma push_macro("GAMEINPUT_E_DEVICE_NOT_FOUND")
#pragma push_macro("GAMEINPUT_E_READING_NOT_FOUND")
#pragma push_macro("GAMEINPUT_E_REFERENCE_READING_TOO_OLD")
#undef GAMEINPUT_E_DEVICE_DISCONNECTED
#undef GAMEINPUT_E_DEVICE_NOT_FOUND
#undef GAMEINPUT_E_READING_NOT_FOUND
#undef GAMEINPUT_E_REFERENCE_READING_TOO_OLD

// Include the NuGet "v3" GameInput header directly for the haptic definitions. It is always on the
// include path through GameInputLibrary, also on platforms whose default header is the GDK "v0" one.
#include "MicrosoftGameInput/GameInput.h"

#pragma pop_macro("GAMEINPUT_E_REFERENCE_READING_TOO_OLD")
#pragma pop_macro("GAMEINPUT_E_READING_NOT_FOUND")
#pragma pop_macro("GAMEINPUT_E_DEVICE_NOT_FOUND")
#pragma pop_macro("GAMEINPUT_E_DEVICE_DISCONNECTED")

THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

// The public constants exist so haptics can be named without the "v3" header; this TU is the one
// place that has that header, so pin them to the real definitions here.
static_assert(UE::GameInput::HapticInfoReadyDeviceStatusV3 == static_cast<uint32>(::GameInput::v3::GameInputDeviceHapticInfoReady), "HapticInfoReadyDeviceStatusV3 must match the v3 GameInputDeviceHapticInfoReady bit");
static_assert(UE::GameInput::MaxHapticLocationsV3 == ::GameInput::v3::GAMEINPUT_HAPTIC_MAX_LOCATIONS, "MaxHapticLocationsV3 must match the v3 GAMEINPUT_HAPTIC_MAX_LOCATIONS");

namespace UE::GameInput
{
	bool IsHapticInfoSupportedV3(IUnknown* GameInputInterface)
	{
		if (!GameInputInterface)
		{
			return false;
		}

		TComPtr<::GameInput::v3::IGameInput> GameInputV3;
		GameInputV3.FromQueryInterface(__uuidof(::GameInput::v3::IGameInput), GameInputInterface);
		return GameInputV3.IsValid();
	}

	bool QueryHapticInfoV3(IUnknown* Device, FGameInputHapticInfo& OutHapticInfo)
	{
		OutHapticInfo.AudioEndpointId.Reset();
		OutHapticInfo.Locations.Reset();

		if (!Device)
		{
			return false;
		}

		// Query the "v3" IGameInputDevice from the device. This fails on runtimes that do not implement
		// the "v3" interface, in which case the device has no haptic info for us.
		TComPtr<::GameInput::v3::IGameInputDevice> DeviceV3;
		DeviceV3.FromQueryInterface(__uuidof(::GameInput::v3::IGameInputDevice), Device);
		if (!DeviceV3.IsValid())
		{
			return false;
		}

		::GameInput::v3::GameInputHapticInfo HapticInfo = {};
		if (FAILED(DeviceV3->GetHapticInfo(&HapticInfo)))
		{
			return false;
		}

		// Bound the read: the endpoint ID is documented as null-terminated, but do not trust that across the ABI.
		const int32 EndpointIdLength = static_cast<int32>(FCString::Strnlen(HapticInfo.audioEndpointId, ::GameInput::v3::GAMEINPUT_HAPTIC_MAX_AUDIO_ENDPOINT_ID_SIZE));
		OutHapticInfo.AudioEndpointId = FString::ConstructFromPtrSize(HapticInfo.audioEndpointId, EndpointIdLength);

		const int32 NumLocations = FMath::Min(static_cast<int32>(HapticInfo.locationCount), MaxHapticLocationsV3);
		OutHapticInfo.Locations.Append(HapticInfo.locations, NumLocations);

		return true;
	}
}
