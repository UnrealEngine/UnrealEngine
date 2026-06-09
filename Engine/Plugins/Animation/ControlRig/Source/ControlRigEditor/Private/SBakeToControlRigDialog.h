// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Widgets/SWindow.h"
#include "Misc/FrameRate.h"
#include "Misc/FrameNumber.h"
#include "ControlRigReduceKeysType.h"

// Params: ReduceType, SmartReduce TolerancePercentage, SmartReduce SampleRate, bResetControls, BakeInterval (display frames)
DECLARE_DELEGATE_FiveParams(FBakeToControlDelegate, EControlRigReduceKeysType, float, FFrameRate, bool, FFrameNumber);

struct BakeToControlRigDialog
{
	static void GetBakeParams(FBakeToControlDelegate& Delegate, const FOnWindowClosed& OnClosedDelegate);
};