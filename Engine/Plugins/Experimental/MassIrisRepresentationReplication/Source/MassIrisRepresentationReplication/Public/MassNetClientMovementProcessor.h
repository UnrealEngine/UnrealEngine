// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "MassNetClientMovementProcessor.generated.h"

#define UE_API MASSIRISREPRESENTATIONREPLICATION_API

/**
 * Client-side processor that interpolates replicated entity positions using
 * the replicated velocity vector. Runs AFTER TickClientProxies applies the
 * latest server snapshot and BEFORE the ISM update processor reads FTransformFragment.
 *
 * Each frame, advances the position by: Position += Velocity * DeltaTime
 *
 * On the next replication update, TickClientProxies overwrites the position
 * with the server's authoritative value, and interpolation resumes from there.
 * This gives smooth per-frame movement between server updates.
 *
 * Only processes entities with FMassNetClientActorReplicatedTag (our replicated entities).
 */
UCLASS(MinimalAPI)
class UMassNetClientMovementProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassNetClientMovementProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};

#undef UE_API
