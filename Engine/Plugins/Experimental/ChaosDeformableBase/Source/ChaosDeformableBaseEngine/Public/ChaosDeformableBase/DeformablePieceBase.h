// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"
#include "DeformablePieceBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class UPhysicsAsset;
struct FManagedArrayCollection;

/**
 * Data shared by the pieces of the multi-piece assets (outfit and deformable).
 * Derived pieces own their typed simulation model and serialize the model and collections.
 */
USTRUCT()
struct FChaosDeformablePieceBase
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FGuid AssetGuid;

	UPROPERTY()
	TObjectPtr<const UPhysicsAsset> PhysicsAsset;

	/** Collections for this piece (one per LOD), deep copied on copy. */
	TArray<TSharedRef<const FManagedArrayCollection>> Collections;

	FChaosDeformablePieceBase() = default;
	UE_API FChaosDeformablePieceBase(FName InName, FGuid InAssetGuid, const UPhysicsAsset* InPhysicsAsset, const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections);
	UE_API FChaosDeformablePieceBase(const FChaosDeformablePieceBase& Other);
	FChaosDeformablePieceBase(FChaosDeformablePieceBase&& Other) = default;
	UE_API FChaosDeformablePieceBase& operator=(const FChaosDeformablePieceBase& Other);
	FChaosDeformablePieceBase& operator=(FChaosDeformablePieceBase&& Other) = default;
	UE_API ~FChaosDeformablePieceBase();

private:
	void DeepCopyCollections(const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections);
};

#undef UE_API
