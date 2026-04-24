// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "MetaHumanMassUAFProcessor.generated.h"

#define UE_API METAHUMANCROWD_API

/**
 * Mass processor that drives animation state for MetaHuman crowd entities on the UnrealAnimFramework (UAF/AnimNext) path.
 * Runs only for entities that have a FMassUAFComponentWrapperFragment (i.e. those with an active UAF component).
 * On the first frame after an ISKM->Actor swap, initializes UAF variables from the resolved ISKM animation state.
 */
UCLASS(MinimalAPI)
class UMetaHumanMassUAFProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMetaHumanMassUAFProcessor();

protected:

	/** Configure the owned FMassEntityQuery instances to express processor's requirements */
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

	/**
	* Execution method for this processor
	* @param EntityManager is the system to execute the lambdas on each entity chunk
	* @param Context is the execution context to be passed when executing the lambdas */
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

#undef UE_API
