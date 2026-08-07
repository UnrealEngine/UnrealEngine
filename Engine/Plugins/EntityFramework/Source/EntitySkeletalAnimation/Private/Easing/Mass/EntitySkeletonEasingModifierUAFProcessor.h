// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "EntitySkeletonEasingModifierUAFProcessor.generated.h"

/** Processor responsible for writing to UAF for easing_modifier(skeleton) */
UCLASS()
class UEntitySkeletonEasingModifierUAFProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UEntitySkeletonEasingModifierUAFProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};