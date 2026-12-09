// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#include "Microsoft/COMPointer.h"
#include "Microsoft/HideMicrosoftPlatformTypes.h"

namespace UE::GameInput
{
	/**
	 * The GameInputDeviceStatus bit that reports a device's haptic info as ready, as defined by the "v3"
	 * header. The GDK "v0" header has no such enumerator, so code compiled against it names the bit through
	 * this constant. GameInputHaptics.cpp static_asserts it against the real "v3" enumerator. It is a
	 * constant rather than an exported function so that header-only consumers (GameInputStringUtils.h)
	 * do not need the GameInputUtilities import library.
	 */
	inline constexpr uint32 HapticInfoReadyDeviceStatusV3 = 0x00200000;

	/** The most haptic locations a device can report (GAMEINPUT_HAPTIC_MAX_LOCATIONS in the "v3" header). */
	inline constexpr int32 MaxHapticLocationsV3 = 8;

	/**
	 * A version-agnostic copy of the "v3" GameInputHapticInfo, so callers do not need the "v3" header. The
	 * GDK "v0" header that some platforms compile against does not define haptics at all.
	 */
	struct FGameInputHapticInfo
	{
		/** The WASAPI device ID of the haptic audio endpoint for the device. */
		FString AudioEndpointId;

		/**
		 * The GameInputHapticLocation GUIDs of the device. Positionally indexed: Locations[i] is output
		 * channel i of the haptic audio endpoint.
		 */
		TArray<GUID, TFixedAllocator<MaxHapticLocationsV3>> Locations;
	};

	/**
	 * True if the GameInput runtime behind the given IGameInput implements the "v3" interface, and so knows
	 * the HapticInfoReadyDeviceStatusV3 device status. Check this before you register for that status.
	 *
	 * This is necessary but not sufficient. The runtime filters what it reports by the API version a client
	 * was created with, so a client created through the GDK "v0" GameInputCreate does not receive haptic
	 * status even when this returns true. Also require that the client was created through a "v3" header.
	 *
	 * @param GameInputInterface	The IGameInput client, passed as IUnknown.
	 */
	GAMEINPUTUTILITIES_API bool IsHapticInfoSupportedV3(IUnknown* GameInputInterface);

	/**
	 * Reads the haptic info of a device by querying its "v3" IGameInputDevice interface. This is the haptic
	 * analogue of QuerySynchronizationInterfaceV0 and ReadTouchPoints: the info comes through QueryInterface
	 * when the "v3" interface is available on the machine, and the call fails gracefully otherwise.
	 *
	 * OutHapticInfo is always reset first. Call this after the device reports HapticInfoReadyDeviceStatusV3.
	 *
	 * @param Device			The live device, passed as IUnknown (every GameInput interface derives from it).
	 * @param OutHapticInfo		Filled with the haptic info of the device.
	 * @return True if the "v3" interface is available and the device returned its haptic info.
	 */
	GAMEINPUTUTILITIES_API bool QueryHapticInfoV3(IUnknown* Device, FGameInputHapticInfo& OutHapticInfo);
}
