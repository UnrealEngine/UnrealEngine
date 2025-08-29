// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MegaPlantLineBatchComponent.h"
#include "MegaPlantSkeletonVisualizerComponent.generated.h"

struct FManagedArrayCollection;

UCLASS(Blueprintable, BlueprintType, meta=(BlueprintSpawnableComponent), MinimalAPI)
class UMegaPlantSkeletonVisualizerComponent : public UMegaPlantLineBatchComponent
{
	GENERATED_BODY()

public:
	UMegaPlantSkeletonVisualizerComponent();

	const FManagedArrayCollection* GetCollection() const;
	void SetCollection(const FManagedArrayCollection* const InSkeletonCollection);

private:
	const FManagedArrayCollection* SkeletonCollection;
};
