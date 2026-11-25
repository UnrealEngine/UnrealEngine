// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Templates/Function.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#include "Microsoft/COMPointer.h"
#include "Microsoft/HideMicrosoftPlatformTypes.h"

namespace UE::GameInput
{
	/**
	 * The GameInputKind bits that identify touch and motion readings, as defined by the GDK "v0" header.
	 * The newer headers dropped these enumerators but left their bit values unused, and the GameInput
	 * runtime still reports them for devices read through the "v0" interface, so they are a stable ABI
	 * contract. GameInputTouch.cpp static_asserts them against the real "v0" enumerators. They are
	 * constants rather than exported functions so that header-only consumers (GameInputStringUtils.h)
	 * do not need the GameInputUtilities import library.
	 */
	inline constexpr uint32 TouchReadingKindV0 = 0x00000100;
	inline constexpr uint32 MotionReadingKindV0 = 0x00001000;

	/**
	 * A version-agnostic snapshot of a single GameInput touch contact. Mirrors the subset of the GDK
	 * "v0" GameInputTouchState that the touch device processor actually consumes, so callers do not need
	 * the "v0" GameInput header - the default ("v3") header dropped touch support entirely.
	 */
	struct FGameInputTouchPoint
	{
		/** Stable identifier for this contact for as long as it stays down. */
		uint64 TouchId = 0;

		/** Touch position across the touch surface, normalized to [0, 1]. */
		float PositionX = 0.0f;
		float PositionY = 0.0f;

		/** Contact pressure, normalized to [0, 1]. */
		float Pressure = 0.0f;
	};

	/**
	 * Reads all active touch contacts from a GameInput reading by querying its GDK "v0" IGameInputReading
	 * interface, which exposes the touch methods the default ("v3") header omits. This is the touch
	 * analogue of QuerySynchronizationInterfaceV0: the contacts are pulled through QueryInterface when
	 * the "v0" interface is available on the machine, and the call is a graceful no-op otherwise.
	 *
	 * OutTouchPoints is always reset first. Returns the number of contacts written; 0 when the reading is
	 * null, does not expose the "v0" touch interface, or reports no active touches.
	 *
	 * Unlike the synchronization interface, the reading is a fresh object each frame, so there is nothing
	 * to cache - query it per reading. The reading is held alive by the caller's TComPtr for the duration.
	 *
	 * @param Reading			The current reading, passed as IUnknown (every GameInput interface derives from it).
	 * @param OutTouchPoints	Filled with the active contacts for this reading.
	 */
	GAMEINPUTUTILITIES_API int32 ReadTouchPoints(IUnknown* Reading, TArray<FGameInputTouchPoint>& OutTouchPoints);

	/**
	 * Reads touch through its own GDK "v0" IGameInput client. The GameInput runtime filters readings by the
	 * API version a client was created with, and the newer versions do not define touch. A client created
	 * through a newer header therefore never receives touch readings, not even through a "v0" interface
	 * queried from it. A client created through the "v0" GameInputCreate does receive them.
	 */
	class FGameInputTouchReaderV0
	{
	public:
		/** Creates the "v0" IGameInput client, on platforms that link the "v0" GameInputCreate. */
		GAMEINPUTUTILITIES_API FGameInputTouchReaderV0();

		/**
		 * Calls Visitor once for each touch reading that arrived since the previous call, oldest first, with the
		 * active contacts of that reading. The first call after construction or Reset visits only the current reading.
		 */
		GAMEINPUTUTILITIES_API void ReadNewTouchReadings(TFunctionRef<void(TConstArrayView<FGameInputTouchPoint>)> Visitor);

		/** Forgets the last visited reading, so the next ReadNewTouchReadings starts from the current reading. */
		GAMEINPUTUTILITIES_API void Reset();

	private:
		/** The "v0" IGameInput, held as IUnknown so the "v0" GameInput header does not leak to callers. */
		TComPtr<IUnknown> GameInputV0;

		/** The newest "v0" IGameInputReading already visited. Null before the first read and after Reset. */
		TComPtr<IUnknown> LastReading;
	};
}
