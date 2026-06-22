// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if GAME_INPUT_SUPPORT

#include "CoreMinimal.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#include "Microsoft/COMPointer.h"
#include "Microsoft/HideMicrosoftPlatformTypes.h"

namespace UE::GameInput
{
	/**
	 * Resolves the "v0" DLI synchronization interface from a device by querying its GDK IGameInputDevice
	 * interface. Returns the interface as an AddRef'd IUnknown (the caller takes ownership and should hold
	 * it in a TComPtr), or nullptr if the "v0" interface cannot be queried or the device does not advertise
	 * synchronization support. Used on runtimes whose default header (e.g. the NuGet "v3" header) does not
	 * expose the DLI methods directly.
	 *
	 * Resolve this ONCE when the device is assigned and cache the result - do not query it every frame. The
	 * per-frame QueryInterface against a just-connected device is what faulted inside the GameInput runtime,
	 * and holding the returned reference also keeps the device alive for as long as the cache is held.
	 *
	 * @param Device	The live device, passed as IUnknown (every GameInput interface derives from it).
	 */
	GAMEINPUTUTILITIES_API IUnknown* QuerySynchronizationInterfaceV0(IUnknown* Device);

	/**
	 * Sends the "v0" DLI synchronization hint through an interface previously resolved by
	 * QuerySynchronizationInterfaceV0. No-op when SyncInterface is null. Performs no QueryInterface itself.
	 *
	 * @param SyncInterface	The cached synchronization interface (see QuerySynchronizationInterfaceV0).
	 */
	GAMEINPUTUTILITIES_API void SendInputSynchronizationHintV0(IUnknown* SyncInterface);
}

#endif	// GAME_INPUT_SUPPORT
