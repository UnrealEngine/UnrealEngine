// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InstancedActorsDebug.h"
#if WITH_INSTANCEDACTORS_DEBUG || UE_INSTANCEDACTORS_FORCE_DEBUG_DRAWING
#include "Mass/EntityQuery.h"
#endif
#include "Mass/Processor.h"
#include "InstancedActorsDebugProcessor.generated.h"


UCLASS()
class UInstancedActorsDebugProcessor : public UMassProcessor
{
	GENERATED_BODY()

protected:
	UInstancedActorsDebugProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

#if WITH_INSTANCEDACTORS_DEBUG || UE_INSTANCEDACTORS_FORCE_DEBUG_DRAWING
	/**
	 *  The query used when drawing instanced actors at Detailed batch LOD
	 *  (see UE::InstancedActors::Debug::bDebugDrawDetailedCurrentRepresentation)
	 */
	FMassEntityQuery DetailedLODEntityQuery;

	/** The query used when "debug all entities" is enabled (see UE::InstancedActors::Debug::bDebugDrawAllEntities)*/
	FMassEntityQuery DebugAllEntityQuery;
#endif
};
