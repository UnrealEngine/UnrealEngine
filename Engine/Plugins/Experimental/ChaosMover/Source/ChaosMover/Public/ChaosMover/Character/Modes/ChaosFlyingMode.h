// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosMover/ChaosCompositeMovementMode.h"

#include "ChaosFlyingMode.generated.h"

#define UE_API CHAOSMOVER_API

/**
 * Chaos character flying mode.
 *
 * Inherits from UChaosCompositeMovementMode. Move generation is delegated to
 * UChaosCharacterFlyingSource (set as MoveSource in the constructor) and physics
 * application to UChaosCharacterAirExecutor (set as MoveExecutor in the constructor).
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosFlyingMode : public UChaosCompositeMovementMode
{
	GENERATED_BODY()

public:
	UE_API UChaosFlyingMode(const FObjectInitializer& ObjectInitializer);
};

#undef UE_API
