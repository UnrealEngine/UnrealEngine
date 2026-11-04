// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerFrameReadAsyncResult.h"

bool UCaptureManagerFrameReadAsyncResult::SetValue(FCaptureManagerFrameReadValue&& InValue)
{
	check(IsInGameThread());
	return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}
