// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameInputTouch.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START

#if PLATFORM_WINDOWS
	// v0/GameInput.h's GameInputDeviceInfo uses APP_LOCAL_DEVICE_ID but does not include its
	// defining header. Pull it in explicitly rather than relying on transitive includes.
	#include <windef.h>
#endif	// PLATFORM_WINDOWS

// Include the GDK "v0" GameInput header directly for the touch reading definitions.
#include "MicrosoftGameInput/v0/GameInput.h"

THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

// The public constants exist so touch/motion kinds can be named without the "v0" header; this TU is
// the one place that has that header, so pin them to the real enumerators here.
static_assert(UE::GameInput::TouchReadingKindV0 == static_cast<uint32>(GameInputKindTouch), "TouchReadingKindV0 must match the GDK v0 GameInputKindTouch bit");
static_assert(UE::GameInput::MotionReadingKindV0 == static_cast<uint32>(GameInputKindMotion), "MotionReadingKindV0 must match the GDK v0 GameInputKindMotion bit");

namespace UE::GameInput
{
	int32 ReadTouchPoints(IUnknown* Reading, TArray<FGameInputTouchPoint>& OutTouchPoints)
	{
		OutTouchPoints.Reset();

		if (!Reading)
		{
			return 0;
		}

		// Query the GDK "v0" IGameInputReading from the reading. This fails on runtimes whose default
		// header doesn't expose the touch interface, in which case there is nothing to read.
		TComPtr<IGameInputReading> TouchReading;
		TouchReading.FromQueryInterface(__uuidof(IGameInputReading), Reading);
		if (!TouchReading.IsValid())
		{
			return 0;
		}

		const uint32 TouchCount = TouchReading->GetTouchCount();
		if (TouchCount == 0)
		{
			return 0;
		}

		// GetTouchCount is an upper bound; GetTouchState returns how many contacts were actually written.
		TArray<GameInputTouchState, TInlineAllocator<8>> InputTouchData;
		InputTouchData.SetNum(static_cast<int32>(TouchCount), EAllowShrinking::No);
		const uint32 ReadCount = TouchReading->GetTouchState(TouchCount, InputTouchData.GetData());

		OutTouchPoints.Reserve(static_cast<int32>(ReadCount));
		for (uint32 Index = 0; Index < ReadCount; ++Index)
		{
			const GameInputTouchState& State = InputTouchData[static_cast<int32>(Index)];

			FGameInputTouchPoint& Point = OutTouchPoints.AddDefaulted_GetRef();
			Point.TouchId = State.touchId;
			Point.PositionX = State.positionX;
			Point.PositionY = State.positionY;
			Point.Pressure = State.pressure;
		}

		return OutTouchPoints.Num();
	}
}
