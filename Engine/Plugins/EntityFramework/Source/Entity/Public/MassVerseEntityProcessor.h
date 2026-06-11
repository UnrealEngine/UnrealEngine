// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassObserverProcessor.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_6
#include "MassSignalProcessorBase.h"
#include "MassCommonTypes.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_6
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