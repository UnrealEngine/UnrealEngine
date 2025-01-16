// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ClothAssetToOutfitCollectionNode.generated.h"

class UChaosClothAsset;

/** Add multiple cloth asset objects to an outfit collection. */
USTRUCT(Meta = (Experimental, DataflowOutfit))
struct FChaosClothAssetToOutfitCollectionNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetToOutfitCollectionNode, "ClothAssetToOutfitCollection", "Outfit", "Cloth Asset Outfit Collection")

public:
	FChaosClothAssetToOutfitCollectionNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	UE::Dataflow::TConnectionReference<TObjectPtr<const UChaosClothAsset>> GetConnectionReference(int32 Index) const;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual TArray<UE::Dataflow::FPin> AddPins() override;
	virtual bool CanAddPin() const override { return true; }
	virtual bool CanRemovePin() const override { return ClothAssets.Num() > NumInitialClothAssets; }
	virtual TArray<UE::Dataflow::FPin> GetPinsToRemove() const override;
	virtual void OnPinRemoved(const UE::Dataflow::FPin& Pin) override;
	virtual void PostSerialize(const FArchive& Ar) override;
	//~ End FDataflowNode interface

	static constexpr int32 NumRequiredInputs = 1;
	static constexpr int32 NumInitialClothAssets = 1;

	/** The cloth assets to import into the collection. */
	UPROPERTY(EditAnywhere, Category = "GetClothAsset")
	TArray<TObjectPtr<const UChaosClothAsset>> ClothAssets;

	/** The outfit output collection. */
	UPROPERTY(EditAnywhere, Category = "GetClothAsset", Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;
};
