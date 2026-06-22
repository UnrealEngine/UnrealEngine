// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameInputSynchronization.h"

#if GAME_INPUT_SUPPORT

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START

#if PLATFORM_WINDOWS
	// v0/GameInput.h's GameInputDeviceInfo uses APP_LOCAL_DEVICE_ID but does not include its
	// defining header. Pull it in explicitly rather than relying on transitive includes.
	#include <windef.h>
#endif	// PLATFORM_WINDOWS

// Include the GDK "v0" GameInput header directly for the DLI definitions.
#include "MicrosoftGameInput/v0/GameInput.h"

THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

namespace UE::GameInput
{
	IUnknown* QuerySynchronizationInterfaceV0(IUnknown* Device)
	{
		if (!Device)
		{
			return nullptr;
		}

		// Query the GDK "v0" IGameInputDevice from the device. This fails on runtimes whose default
		// header doesn't expose the interface, in which case there is nothing to do.
		TComPtr<IGameInputDevice> SyncDevice;
		SyncDevice.FromQueryInterface(__uuidof(IGameInputDevice), Device);
		if (!SyncDevice.IsValid())
		{
			return nullptr;
		}

		// Only retain the interface for devices which advertise synchronization support, so the cache
		// stays null - and the per-frame send a no-op - for everything else.
		const GameInputDeviceInfo* Info = SyncDevice->GetDeviceInfo();
		if (!Info || (Info->capabilities & GameInputDeviceCapabilitySynchronization) == 0)
		{
			return nullptr;
		}

		// Hand the queried reference to the caller without an extra AddRef/Release round-trip.
		IGameInputDevice* Result = SyncDevice.Get();
		SyncDevice.Detach();
		return Result;
	}

	void SendInputSynchronizationHintV0(IUnknown* SyncInterface)
	{
		if (!SyncInterface)
		{
			return;
		}

		// SyncInterface was resolved via QueryInterface for the v0 IGameInputDevice, so it is one.
		static_cast<IGameInputDevice*>(SyncInterface)->SendInputSynchronizationHint();
	}
}

#endif	// GAME_INPUT_SUPPORT
