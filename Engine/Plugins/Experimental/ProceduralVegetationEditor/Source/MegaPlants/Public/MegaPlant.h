// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
#include "PCGGraph.h"
#include "MegaPlant.generated.h"

class UMegaPlantRecipeDataAsset;

UCLASS(MinimalAPI)
class UMegaPlantGraph : public UPCGGraph
{
	GENERATED_BODY()

public:
	UMegaPlantGraph(const FObjectInitializer& ObjectInitializer)
		: UPCGGraph(ObjectInitializer)
	{
#if WITH_EDITOR
		// Hides input and output nodes
		SetHiddenFlagInputNode(/*bHidden=*/true);
		SetHiddenFlagOutputNode(/*bHidden=*/true);
#endif
	}
};

/**
 * Asset type for procedural plant generation
 */
UCLASS()
class MEGAPLANTS_API UMegaPlant : public UObject
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UMegaPlantGraph> Graph;

public:
	TObjectPtr<UMegaPlantGraph>& GetGraph() { return Graph; }
	const TObjectPtr<UMegaPlantGraph>& GetGraph() const { return Graph; }

	void CreateGraph(const UMegaPlantGraph* InGraph = nullptr);

#if WITH_EDITOR
	void CreateGraphFromRecipe(const TObjectPtr<UMegaPlantRecipeDataAsset> Recipe);
#endif
};
