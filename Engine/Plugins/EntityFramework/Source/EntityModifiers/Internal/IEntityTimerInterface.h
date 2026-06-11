// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "IEntityTimerInterface.generated.h"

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
	// Get the lifetime, if any, that this timer has (can be infinite)
	virtual TOptional<double> GetLifetime() const = 0;

	// Called back when the timer is completed (from Mass)
	virtual void OnTimerCompleted() = 0;
};