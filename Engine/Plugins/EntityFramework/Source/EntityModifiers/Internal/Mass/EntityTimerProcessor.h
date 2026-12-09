// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "EntityTimerProcessor.generated.h"

/** Processor responsible for timers - just polls the time delta and fires an OnTimerCompleted callback when completed */
UCLASS(MinimalAPI)
class UEntityTimerProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UEntityTimerProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	// Get the current clock time, varies depending on Entity.Modifiers.UseWorldTimeForEntityTimers
	static double GetClockTime(TNotNull<UWorld*> InWorld);

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};