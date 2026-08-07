// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "EntityModifierRelevancyProcessor.generated.h"

/** Processor responsible for tracking modifier relevancy */
UCLASS()
class UEntityModifierRelevancyProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UEntityModifierRelevancyProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};
