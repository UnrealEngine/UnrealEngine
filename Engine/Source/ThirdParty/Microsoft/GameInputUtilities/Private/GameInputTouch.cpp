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

DEFINE_LOG_CATEGORY_STATIC(LogGameInputTouch, Log, All);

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

	FGameInputTouchReaderV0::FGameInputTouchReaderV0()
	{
		// The "v0" GameInputCreate is exported by the GDK platform library, but not by the NuGet GameInput
		// library that Windows links, so there is no "v0" client on Windows.
#if !PLATFORM_WINDOWS
		TComPtr<IGameInput> CreatedGameInput;
		const HRESULT CreateResult = GameInputCreate(&CreatedGameInput);
		if (SUCCEEDED(CreateResult))
		{
			GameInputV0 = CreatedGameInput.Get();
		}
		UE_LOGF(LogGameInputTouch, Log,"[FGameInputTouchReaderV0] Created a GDK \"v0\" IGameInput to read touch (HRESULT 0x%08X).", static_cast<uint32>(CreateResult));
#endif	// !PLATFORM_WINDOWS
	}

	void FGameInputTouchReaderV0::ReadNewTouchReadings(TFunctionRef<void(TConstArrayView<FGameInputTouchPoint>)> Visitor)
	{
		if (!GameInputV0.IsValid())
		{
			return;
		}

		// GameInputV0 was created through the "v0" GameInputCreate, so it is a "v0" IGameInput.
		IGameInput* GameInputInterface = static_cast<IGameInput*>(GameInputV0.Get());

		// A null device reads the newest touch reading of any device.
		TComPtr<IGameInputReading> CurrentReading;
		if (FAILED(GameInputInterface->GetCurrentReading(GameInputKindTouch, nullptr, &CurrentReading)) || !CurrentReading.IsValid())
		{
			return;
		}

		const uint64 CurrentTimestamp = CurrentReading->GetTimestamp();
		TArray<FGameInputTouchPoint> TouchPoints;

		if (IGameInputReading* PreviousReading = static_cast<IGameInputReading*>(LastReading.Get()))
		{
			// Readings can share a timestamp, so identity decides whether the current reading was already visited.
			if (PreviousReading == CurrentReading.Get() || PreviousReading->GetTimestamp() > CurrentTimestamp)
			{
				return;
			}

			// Visit every reading after the last visited one, so a contact that starts and ends between two
			// calls still sends its events.
			TComPtr<IGameInputReading> ReferenceReading(PreviousReading);
			while (true)
			{
				// GetNextReading does not accept a null device, so use the device that produced the reference reading.
				TComPtr<IGameInputDevice> ReadingDevice;
				ReferenceReading->GetDevice(&ReadingDevice);

				TComPtr<IGameInputReading> NextReading;
				if (FAILED(GameInputInterface->GetNextReading(ReferenceReading.Get(), GameInputKindTouch, ReadingDevice.Get(), &NextReading)) || !NextReading.IsValid())
				{
					break;
				}

				ReadTouchPoints(NextReading.Get(), TouchPoints);
				Visitor(TouchPoints);

				ReferenceReading = NextReading.Get();
				if (ReferenceReading.Get() == CurrentReading.Get() || ReferenceReading->GetTimestamp() > CurrentTimestamp)
				{
					LastReading = ReferenceReading.Get();
					return;
				}
			}
		}

		// There was no previous reading, or it is no longer in the reading history of the runtime.
		// Continue from the current reading.
		ReadTouchPoints(CurrentReading.Get(), TouchPoints);
		Visitor(TouchPoints);
		LastReading = CurrentReading.Get();
	}

	void FGameInputTouchReaderV0::Reset()
	{
		LastReading.Reset();
	}
}
