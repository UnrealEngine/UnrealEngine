// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "ExecCaptureReplayProxy.generated.h"

class FExecutionCapturePlayer;

// Stand-in object for replayed object-update nodes (see FExecutionCapturePlayer). The captured
// object cannot exist during replay, but the node must still invoke an update so the events
// captured inside its execution windows (registrations, signals, unregisters made by the original
// update callback) drain at the same point of the frame. Compiled unconditionally because UHT
// does not honor the capture #if guards; the update no-ops unless a replay wired it up.
UCLASS(MinimalAPI, Transient)
class UExecCaptureReplayProxy : public UObject
{
	GENERATED_BODY()

public:
	void ReplayUpdate(float DeltaTime);

	FExecutionCapturePlayer* Player = nullptr;
	uint32 CapturedNodeId = static_cast<uint32>(INDEX_NONE);
};
