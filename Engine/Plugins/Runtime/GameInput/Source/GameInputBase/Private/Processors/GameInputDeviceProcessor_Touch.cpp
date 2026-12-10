// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Processors/GameInputDeviceProcessor_Touch.h"

#include "Framework/Application/SlateApplication.h"
#include "GameInputLogging.h"
#include "GameInputTouch.h"
#include "GameInputUtils.h"
#include "HAL/ConsoleManager.h"

namespace GameInputDevicePreProcessorCVars
{
	bool bEnableTouchPressureCorrection = false;
	FAutoConsoleVariableRef CVarEnableTouchPressureCorrection(
		TEXT("GameInputDeviceProcessor.EnableTouchPressureCorrection"),
		bEnableTouchPressureCorrection,
		TEXT("This enables overriding touch input pressure in case the readings received by the touch input device preprocessor is considered too small."));

	float TouchPressureCorrectionValue = 1.f;
	FAutoConsoleVariableRef CVarTouchPressureCorrectionValue(
		TEXT("GameInputDeviceProcessor.TouchPressureCorrectionValue"),
		TouchPressureCorrectionValue,
		TEXT("Touch pressure value to be used in case the touch input device preprocessor receives a reading that is considered to be too small"));
}; // namespace GameInputDevicePreProcessorCVars

bool FGameInputTouchDeviceProcessor::ProcessInput(const FGameInputEventParams& Params)
{
	// Read the new touch events. The touch reading methods live only on the GDK "v0" IGameInputReading,
	// so go through the GameInputUtilities shim, which queries that interface via IUnknown. This keeps the
	// touch processor compiling against GameInput headers (e.g. the NuGet "v3" header) that no longer
	// declare touch, and degrades to an empty read when the touch interface isn't available on the machine.
	TArray<UE::GameInput::FGameInputTouchPoint> InputTouchData;
	UE::GameInput::ReadTouchPoints(Params.Reading, InputTouchData);

	return ProcessTouchPoints(InputTouchData, Params.MessageHandler, Params.PlatformUserId, Params.InputDeviceId);
}

bool FGameInputTouchDeviceProcessor::ProcessTouchPoints(
	TConstArrayView<UE::GameInput::FGameInputTouchPoint> TouchPoints,
	const TSharedPtr<FGenericApplicationMessageHandler>& MessageHandler,
	FPlatformUserId PlatformUserId,
	FInputDeviceId InputDeviceId)
{
	// no new touch events and we dont have any previous inputs
	if (TouchPoints.IsEmpty() && ActiveTouchPoints == 0)
	{
		return false;
	}

	// We can't tell slate about input messages from an invalid platform user
	if (!PlatformUserId.IsValid())
	{
		UE_LOGF(LogGameInput, Verbose, "[FGameInputTouchDeviceProcessor::EvaluateButtonStates] Attempting to evaluate button states with an invalid platform user id of '%d'. The button messages will not be sent.", PlatformUserId.GetInternalId());
		return false;
	}

	auto FindOrAddTouch = [](TArray<FTouchData>& TouchStates, const UE::GameInput::FGameInputTouchPoint& NewTouchData) -> int32
	{
		int32 Index = TouchStates.IndexOfByPredicate([&](const FTouchData& A) {return A.TouchId == NewTouchData.TouchId; });
		if (Index == INDEX_NONE)
		{
			// check if we have a free slot
			Index = TouchStates.IndexOfByPredicate([&](const FTouchData& A) {return A.TouchId == INDEX_NONE; });

			// no free slot - create a new one. (NB. We will never receive more than GameInputDeviceInfo::touchPointCount separate touches)
			if (Index == INDEX_NONE)
			{
				Index = TouchStates.Add(FTouchData());
			}
		}
		return Index;
	};

	// Reset the active touch state from the previous frame
	for (FTouchData& TouchData : PreviousTouchData)
	{
		TouchData.bIsActive = false;
	}

	// process all previous frame events and check if there are in list of new events for this frame
	for (const UE::GameInput::FGameInputTouchPoint& InputTouch : TouchPoints)
	{
		// search for the same touchId in the new events list
		int32 Index = FindOrAddTouch(PreviousTouchData, InputTouch);

		if (Index == INDEX_NONE)
		{
			continue;
		}

		FTouchData& TouchState = PreviousTouchData[Index];

		// need to scale by resolution
		FVector2D NewPosition = FVector2D(InputTouch.PositionX * (float)MaxTouchX, InputTouch.PositionY * (float)MaxTouchY).RoundToVector();

		// reading may fail to have a proper nonzero touch pressure, so we correct it
		const bool bShouldCorrectTouchPressure = GameInputDevicePreProcessorCVars::bEnableTouchPressureCorrection && FMath::Abs(InputTouch.Pressure) < GameInputDevicePreProcessorCVars::TouchPressureCorrectionValue;
		const float NewTouchPressure = bShouldCorrectTouchPressure ? GameInputDevicePreProcessorCVars::TouchPressureCorrectionValue : InputTouch.Pressure;

		if (TouchState.TouchId == INDEX_NONE)
		{
			MessageHandler->OnTouchStarted(nullptr, NewPosition, NewTouchPressure, Index, PlatformUserId, InputDeviceId);
			TouchState.TouchId = InputTouch.TouchId;
			ActiveTouchPoints++;
		}
		else if (NewPosition != TouchState.Position)
		{
			if (!TouchState.bHasMoved)
			{
				MessageHandler->OnTouchFirstMove(NewPosition, NewTouchPressure, Index, PlatformUserId, InputDeviceId);
				TouchState.bHasMoved = true;
			}
			else
			{
				MessageHandler->OnTouchMoved(NewPosition, NewTouchPressure, Index, PlatformUserId, InputDeviceId);
			}
		}

		if (TouchState.Pressure != NewTouchPressure)
		{
			MessageHandler->OnTouchForceChanged(NewPosition, NewTouchPressure, Index, PlatformUserId, InputDeviceId);
		}

		TouchState.Pressure = NewTouchPressure;
		TouchState.Position = NewPosition;
		TouchState.bIsActive = true;
	}

	// process all new event that where not in the stack
	for (int32 Index = 0; Index < PreviousTouchData.Num(); Index++)
	{
		FTouchData& TouchData = PreviousTouchData[Index];
		if (!TouchData.bIsActive && TouchData.TouchId != INDEX_NONE)
		{
			MessageHandler->OnTouchEnded(TouchData.Position, Index, PlatformUserId, InputDeviceId);
			TouchData = FTouchData();
			ActiveTouchPoints--;
		}
	}

	check(ActiveTouchPoints >= 0);

	return true;
}

void FGameInputTouchDeviceProcessor::ClearState(const FGameInputEventParams& Params)
{
	// There is nothing to be done for touch data clearing...
}

GameInputKind FGameInputTouchDeviceProcessor::GetSupportedReadingKind() const
{
	return static_cast<GameInputKind>(UE::GameInput::TouchReadingKindV0);
}
