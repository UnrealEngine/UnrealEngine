// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "Templates/SharedPointer.h"
#include "ClothSimulationModel.generated.h"

struct FReferenceSkeleton;
struct FManagedArrayCollection;
struct FChaosDeformableLodTransitionDataCache;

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
	CHAOSCLOTHASSETENGINE_API FChaosClothSimulationModel(const TArray<TSharedRef<const FManagedArrayCollection>>& ClothCollections, const FReferenceSkeleton& ReferenceSkeleton, TArray<FChaosDeformableLodTransitionDataCache>* InOutTransitionCache = nullptr);

	void CalculateLODTransitionUpDownData(TArray<FChaosDeformableLodTransitionDataCache>* InOutTransitionCache = nullptr);

	virtual UScriptStruct* TypedScriptStruct() const override { return StaticStruct(); }
};
