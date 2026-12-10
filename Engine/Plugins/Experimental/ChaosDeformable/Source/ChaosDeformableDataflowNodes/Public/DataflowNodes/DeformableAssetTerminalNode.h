// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Dataflow/DataflowFunctionProperty.h"
#include "Dataflow/DataflowTerminalNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "DataflowNodes/DeformableAssetAnyType.h"

#include "DeformableAssetTerminalNode.generated.h"

/** Deformable terminal node to generate a deformable asset from assets. */
USTRUCT(Meta = (DataflowDeformable, DataflowTerminal))
struct FDeformableAssetTerminalNode : public FDataflowTerminalNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDeformableAssetTerminalNode, "DeformableAssetTerminal", "Deformable", "Deformable Terminal")  // TODO: Should the category be Terminal instead like all other terminal nodes

public:
	/** Input assets merged into the deformable asset. */
	UPROPERTY()
	TArray<FDeformableSupportedAssetOrArrayAnyType> Assets;

	/**
	 * Refresh the asset even if the inputs haven't changed.
	 * Note that it is not required to manually refresh the deformable asset, this is done automatically when there is a change in the Dataflow.
	 * This function is a developper utility used for debugging.
	 */
	UPROPERTY(EditAnywhere, Transient, Category = "Deformable Asset Terminal", Meta = (DisplayName = "Refresh Asset", ButtonImage = "Icons.Refresh"))
	FDataflowFunctionProperty Refresh;

	FDeformableAssetTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

#if WITH_EDITOR
	void HealPhantomConnections() const;
#endif

private:
	//~ Begin FDataflowNode interface
	virtual UClass* GetAssetClass() const override;
	virtual void SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const override;
	virtual void Evaluate(UE::Dataflow::FContext& Context) const override {}
	virtual TArray<UE::Dataflow::FPin> AddPins() override;
	virtual bool CanAddPin() const override { return true; }
	virtual bool CanRemovePin() const override { return Assets.Num() > NumInitialAssets; }
	virtual TArray<UE::Dataflow::FPin> GetPinsToRemove() const override;
	virtual void OnPinRemoved(const UE::Dataflow::FPin& Pin) override;
	virtual void PostSerialize(const FArchive& Ar) override;
	//~ End FDataflowNode interface

	UE::Dataflow::TConnectionReference<FDeformableSupportedAssetOrArrayAnyType> GetConnectionReference(int32 Index) const;

	/** The per-LOD ManagedArrayCollections holding solver config and cross-asset constraints (entry 0 carries the LOD-invariant keys). */
	UPROPERTY(Meta = (DataflowInput))
	TArray<FManagedArrayCollection> DeformableCollections;

	// This is for runtime only--used to determine if only properties need to be updated.
	// The node is shared by every asset referencing this Dataflow, so the checksum is only valid for the asset it was computed against.
	mutable bool bClothCollectionChecksumValid = false;
	mutable uint32 ClothColllectionChecksum = 0;
	mutable FName ClothCollectionChecksumAssetName;
	static constexpr int32 NumRequiredInputs = 1; //Deformable Collection input
	static constexpr int32 NumInitialAssets = 1;
};