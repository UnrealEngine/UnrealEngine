// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "MTFDeferredMessages.generated.h"

// Worker -> controller ack: the op was received but its reply comes later (deferred reply or parked for a frame schedule). The controller stops resending it and extends its wait.
USTRUCT()
struct FMTFOpDeferred
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid SessionGuid;

	UPROPERTY()
	int32 CorrelationId = 0;

	// Longest the worker keeps the op open; 0 for a schedule park, which ends within a few frames.
	UPROPERTY()
	double TimeoutSeconds = 0.0;
};
