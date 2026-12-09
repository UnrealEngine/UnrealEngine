// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "IEntityTimerInterface.generated.h"

#define UE_API ENTITYMODIFIERS_API

UINTERFACE()
class UEntityTimerInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface used to provide timing information to UEntityTimerProcessor
class IEntityTimerInterface
{
	GENERATED_BODY()

public:
	// Predefined events
	UE_API static const FLazyName FinishEvent;
	UE_API static const FLazyName LoopEvent;

	// Called back when the timer is completed (from Mass)
	virtual void OnTimerEvent(FName InTimerEvent) = 0;
};

#undef UE_API