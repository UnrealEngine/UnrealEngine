// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "UObject/WeakInterfacePtr.h"
#include "EntityTimerFragment.generated.h"

#define UE_API ENTITYMODIFIERS_API

class IEntityTimerInterface;

/** Fragment holding timer values and a callback object to call whgen the timer is completed */
USTRUCT()
struct FEntityTimerFragment : public FMassFragment
{
	GENERATED_BODY()
	
	FEntityTimerFragment() = default;
	UE_API explicit FEntityTimerFragment(TNonNullPtr<IEntityTimerInterface> InTimer);

	UE_API void SetEndTime(double InEndTime);

	TWeakInterfacePtr<IEntityTimerInterface> Timer;
	double StartTime = 0.0;
	double EndTime = 0.0;
	bool bExpired = false;
};

#undef UE_API