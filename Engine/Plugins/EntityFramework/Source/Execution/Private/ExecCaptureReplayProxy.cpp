// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
