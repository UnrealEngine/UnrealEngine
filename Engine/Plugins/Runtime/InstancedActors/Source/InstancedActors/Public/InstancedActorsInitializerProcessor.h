// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "InstancedActorsInitializerProcessor.generated.h"


class UInstancedActorsData;

USTRUCT()
struct FInstancedActorsMassSpawnData
{
	GENERATED_BODY()

	TWeakObjectPtr<UInstancedActorsData> InstanceData;

	/**
	 * Transform view starts at absolute slot zero and ends at the batch limit
	 * Caller prepares the template, counts, bounds and empty Entities slots before spawning
	 * NumEntities must match the spawn count, not the number of candidate slots
	 * Without indices, use the first NumEntities nonzero scale transforms from FirstInstanceIndex
	 * Keep transform and entity arrays stable until the synchronous spawn call returns
	 */
	TConstArrayView<FTransform> InstanceTransforms;
	int32 FirstInstanceIndex = 0;
	int32 NumEntities = 0;

	// Optional strictly increasing absolute indices, storage must outlive the synchronous spawn call
	TConstArrayView<int32> InstanceIndices;
};

/** Initializes the fragments of all entities that fit the query specified in ConfigureQueries, which are all considered Instanced Actors. */
UCLASS()
class UInstancedActorsInitializerProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UInstancedActorsInitializerProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};
