// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassSkinnedMeshRepresentationTypes.h"

#include "MassCharacterAnimSyncDesc.generated.h"

class UAnimSequence;
class UBlendSpace;

/**
 * Data exchanged between Mass ISKM and Actor AnimBP during representation transitions.
 * On ISKM->Actor swap, Mass populates this with the current ISKM state.
 * On subsequent Actor frames, the Actor populates this with its current AnimBP state.
 */
USTRUCT(BlueprintType)
struct FMassCharacterAnimSyncDesc
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	TObjectPtr<UAnimSequence> AnimSequence = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float Position = 0.0f;
};

/** Actor-friendly blendspace state per ISKM layer. */
USTRUCT(BlueprintType)
struct FMassCharacterBlendSpaceSyncDesc
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	uint8 LayerIndex = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	TObjectPtr<UBlendSpace> BlendSpace = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	FVector2f BlendPosition = FVector2f::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float Position = 0.0f;
};

/** Actor-friendly manual layer state per ISKM layer. */
USTRUCT(BlueprintType)
struct FMassCharacterManualSyncDesc
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	uint8 LayerIndex = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	TObjectPtr<UAnimSequence> AnimSequence = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float Position = 0.0f;
};
