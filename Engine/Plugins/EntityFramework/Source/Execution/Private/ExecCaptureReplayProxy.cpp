// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecCaptureReplayProxy.h"
#include "ExecutionManagerCapture.h"

void UExecCaptureReplayProxy::ReplayUpdate(float DeltaTime)
{
#if UE_ENABLE_EXECUTIONMANAGER_CAPTURE
	if (Player)
	{
		Player->DrainNodeBatch(CapturedNodeId);
	}
#endif
}
