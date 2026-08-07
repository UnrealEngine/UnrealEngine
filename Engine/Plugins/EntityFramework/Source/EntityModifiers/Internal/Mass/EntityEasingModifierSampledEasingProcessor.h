// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "EntityEasingModifierSampledEasingProcessor.generated.h"

/** Processor responsible for processing sampled Verse easing modifiers used by easing_modifiers */
UCLASS()
class UEntityEasingModifierSampledEasingProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UEntityEasingModifierSampledEasingProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};
