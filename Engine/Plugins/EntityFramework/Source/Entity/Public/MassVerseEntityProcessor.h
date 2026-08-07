// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "MassVerseEntityProcessor.generated.h"

UCLASS(MinimalAPI)
class UMassVerseEntityAdderProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UMassVerseEntityAdderProcessor();

protected:
	ENTITY_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	ENTITY_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery Query = FMassEntityQuery();
};

UCLASS(MinimalAPI)
class UMassVerseEntityRemoverProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UMassVerseEntityRemoverProcessor();

protected:
	ENTITY_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	ENTITY_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery Query = FMassEntityQuery();
};