// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerInspectionAsyncResult.h"

void UCaptureManagerInspectionAsyncResult::Complete(
	FCaptureManagerCapturedTakeInspection&& InValue,
	ECaptureManagerInspectionError InError,
	const FString& InErrorMessage)
{
	// The worker marshals back to the game thread before calling this, so the reflected properties below
	// can be written directly instead of being deferred into the completion callback.
	check(IsInGameThread());

	Value = MoveTemp(InValue);
	InspectionError = InError;

	if (InspectionError != ECaptureManagerInspectionError::None)
	{
		SetError(InErrorMessage);
		return;
	}

	MaybeBroadcastCompletion([]() -> void
		{
			// The payload is already published above; completion only needs to flip the result state.
		});
}
