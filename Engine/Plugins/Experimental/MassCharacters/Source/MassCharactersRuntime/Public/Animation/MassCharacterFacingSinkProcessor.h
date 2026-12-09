// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"

#include "MassCharacterFacingSinkProcessor.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/**
 * Client side. Applies the facing offset to the entity transform. Runs after the drivers that set the
 * angle and after interpolation has produced this frame's rotation.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Facing Sink"))
class UMassCharacterFacingSinkProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterFacingSinkProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

#undef UE_API
