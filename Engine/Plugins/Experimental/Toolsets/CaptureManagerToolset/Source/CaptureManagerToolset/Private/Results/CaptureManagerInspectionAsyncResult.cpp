// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerInspectionAsyncResult.h"

void UCaptureManagerInspectionAsyncResult::SetValue(FCaptureManagerCapturedTakeInspection&& InValue)
{
	// The worker marshals back to the game thread before calling this, so the reflected properties below
	// can be written directly instead of being deferred into the completion callback.
	check(IsInGameThread());
	MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}
