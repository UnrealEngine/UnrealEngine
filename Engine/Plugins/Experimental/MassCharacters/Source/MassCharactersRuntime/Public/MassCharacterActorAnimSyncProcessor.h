// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"

#include "MassCharacterActorAnimSyncProcessor.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/**
 * Bidirectional animation sync between Mass ISKM and Actor AnimBP.
 *
 * On ISKM->Actor swap: reads current ISKM animation state and pushes it to the Actor
 * via IMassCharacterAnimSyncInterface so the AnimBP can start in sync.
 *
 * On Actor->ISKM swap: reads the Actor's final animation state and writes it back
 * to ISKM fragments so the instanced mesh picks up seamlessly.
 *
 * On subsequent Actor frames: keeps ISKM fragment data warm and pushes updated
 * LOD significance to the Actor.
 *
 * Only processes entities whose Actor implements IMassCharacterAnimSyncInterface.
 * Actors that do not implement the interface are silently skipped.
 *
 * Game-thread only (Blueprint interface dispatch is not thread-safe).
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Actor Anim Sync"))
class UMassCharacterActorAnimSyncProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterActorAnimSyncProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

#undef UE_API
