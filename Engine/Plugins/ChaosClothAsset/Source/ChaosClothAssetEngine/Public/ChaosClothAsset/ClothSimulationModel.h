// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "Templates/SharedPointer.h"
#include "ClothSimulationModel.generated.h"

struct FReferenceSkeleton;
struct FManagedArrayCollection;
struct FChaosClothAssetLodTransitionDataCache;

/** Deprecated name kept for source compatibility; the LOD model is now shared across the deformable asset family. */
using FChaosClothSimulationLodModel = FChaosDeformableSimulationLodModel;

/**
 * Cloth simulation model.
 * Specializes the shared deformable simulation model with the build step from cloth collections.
 */
USTRUCT()
struct FChaosClothSimulationModel : public FChaosDeformableSimulationModelBase
{
	GENERATED_BODY()

	FChaosClothSimulationModel() = default;
	CHAOSCLOTHASSETENGINE_API FChaosClothSimulationModel(const TArray<TSharedRef<const FManagedArrayCollection>>& ClothCollections, const FReferenceSkeleton& ReferenceSkeleton, TArray<FChaosClothAssetLodTransitionDataCache>* InOutTransitionCache = nullptr);

	void CalculateLODTransitionUpDownData(TArray<FChaosClothAssetLodTransitionDataCache>* InOutTransitionCache = nullptr);

	virtual UScriptStruct* TypedScriptStruct() const override { return StaticStruct(); }
};
