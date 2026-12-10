// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Processors/IGameInputDeviceProcessor.h"

namespace UE::GameInput
{
	struct FGameInputTouchPoint;
}

/**
* Processor for touch inputs
*/
class FGameInputTouchDeviceProcessor : public IGameInputDeviceProcessor
{
public:
	/**
	 * Sends touch events for the active contacts of one touch reading, by comparing them with the contacts
	 * of the previous call. An empty TouchPoints ends every active touch.
	 *
	 * @return True if any touch events were sent.
	 */
	GAMEINPUTBASE_API bool ProcessTouchPoints(
		TConstArrayView<UE::GameInput::FGameInputTouchPoint> TouchPoints,
		const TSharedPtr<FGenericApplicationMessageHandler>& MessageHandler,
		FPlatformUserId PlatformUserId,
		FInputDeviceId InputDeviceId);

protected:
	GAMEINPUTBASE_API virtual bool ProcessInput(const FGameInputEventParams& Params) override;
	GAMEINPUTBASE_API virtual void ClearState(const FGameInputEventParams& Params) override;
	GAMEINPUTBASE_API virtual GameInputKind GetSupportedReadingKind() const override;

	struct FTouchData
	{
		FTouchData()
		{
			TouchId = INDEX_NONE;
			Position = FVector2D::ZeroVector;
			Pressure = 0.0f;
			bHasMoved = false;
			bIsActive = false;
		}

		int64 TouchId;
		FVector2D Position;
		float Pressure;
		bool bHasMoved;
		bool bIsActive;
	};
	TArray<FTouchData> PreviousTouchData;
	int32 ActiveTouchPoints = 0;

	// The max touch X and Y of the touch region to let us scale input based on the size of the touch area
	int32 MaxTouchX = 1920;
	int32 MaxTouchY = 1080;
};
