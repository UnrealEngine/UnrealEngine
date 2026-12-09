// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosOutfitAsset/OutfitAssetWeightedValue.h"
#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "SimulationOutfitVertexSpringConfigNode.generated.h"

class UChaosOutfit;

// TODO: The construction method enum, the construction set and the weighted values mirror the cloth vertex spring node's, share them once a common config node module exists

/** Method for generating springs between the source and target piece vertices. */
UENUM()
enum struct EChaosOutfitAssetVertexSpringConstructionMethod
{
	// For each source, connect the closest target
	SourceToClosestTarget,
	// For each source/target, connect the closest vertex in the other set.
	ClosestSourceToClosestTarget,
	// For each source/target, connect to all vertices in the other set.
	AllSourceToAllTargets,
};

/** A pair of vertex selections to tie together, each found on a different piece of the Outfit, and the method used to pair their vertices. */
USTRUCT()
struct FChaosOutfitAssetVertexSpringConstructionSet
{
	GENERATED_USTRUCT_BODY()

	/** Vertex selection of the source piece. At each LOD where it exists, exactly one piece must have it. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Construction")
	FString SourceVertexSelection = TEXT("SourceVertices");

	/** Vertex selection of the target piece. At each LOD where it exists, exactly one other piece must have it. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Construction")
	FString TargetVertexSelection = TEXT("TargetVertices");

	/** Construction method used to connect the two selections. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Construction")
	EChaosOutfitAssetVertexSpringConstructionMethod ConstructionMethod = EChaosOutfitAssetVertexSpringConstructionMethod::SourceToClosestTarget;
};

/**
 * Add vertex-vertex springs between pieces of an Outfit and set their stiffness and damping properties.
 * Each construction set names a source and a target vertex selection, each found on exactly one piece at each LOD where it exists, and pairs their vertices.
 * Author the selections (and optional weight maps) on the cloth assets before they are added to the Outfit, sharing the names through a Dataflow variable.
 * Springs are stored at the Outfit level and applied by the solver between the two pieces' simulation meshes.
 */
USTRUCT(Meta = (Experimental, DataflowOutfit))
struct FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode, "SimulationOutfitVertexSpringConfig", "Outfit", "Outfit Simulation Vertex Spring")

public:
	FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual TArray<UE::Dataflow::FPin> AddPins() override;
	virtual bool CanAddPin() const override { return true; }
	virtual bool CanRemovePin() const override { return ConstructionSets.Num() > NumInitialConstructionSets; }
	virtual TArray<UE::Dataflow::FPin> GetPinsToRemove() const override;
	virtual void OnPinRemoved(const UE::Dataflow::FPin& Pin) override;
	virtual void PostSerialize(const FArchive& Ar) override;
	//~ End FDataflowNode interface

	UE::Dataflow::TConnectionReference<FString> GetSourceConnectionReference(int32 Index) const;
	UE::Dataflow::TConnectionReference<FString> GetTargetConnectionReference(int32 Index) const;

	static constexpr int32 NumRequiredInputs = 4;  // Non construction set inputs
	static constexpr int32 NumInitialConstructionSets = 1;

	/** The Outfit to add the springs to. */
	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Outfit"))
	TObjectPtr<const UChaosOutfit> Outfit;

	/** The Outfit cross cloth collections holding the springs, one per LOD, for inspection. */
	UPROPERTY(Meta = (DataflowOutput))
	TArray<FManagedArrayCollection> CrossClothCollections;

	/** Pairs of vertex selections to tie together. Add pins to the node to add construction sets. */
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Outfit Vertex Spring Construction", Meta = (SkipInDisplayNameChain))
	TArray<FChaosOutfitAssetVertexSpringConstructionSet> ConstructionSets;

	/** Scale applied to the rest lengths of the springs. A value of 1 preserves the distance between the two rest collections. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Construction", Meta = (ClampMin = "0", UIMax = "10"))
	float RestLengthScale = 1.f;

	/**
	 * Optional name of the constraint set created by this node, unique among the vertex spring nodes of the Outfit.
	 * A named set registers its properties with an "_<SetName>" suffix, e.g. "VertexSpringExtensionStiffness_<SetName>".
	 */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Properties")
	FString ConstraintSetName;

	// Weight maps are looked up by name on both pieces: each spring uses the mean of its two end point weights when both pieces have the map, the one side's weight when only one piece has it, and Low when neither does.
	// The values are baked at construction time, so the Animatable flag has no effect yet.

	/** Spring stiffness applied when the spring is longer than its rest length. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Properties", Meta = (UIMin = "0", UIMax = "10000", ClampMin = "0", ClampMax = "10000000"))
	FChaosOutfitAssetWeightedValue VertexSpringExtensionStiffness = { true, 100.f, 100.f, TEXT("VertexSpringExtensionStiffness") };

	/** Spring stiffness applied when the spring is shorter than its rest length. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Properties", Meta = (UIMin = "0", UIMax = "10000", ClampMin = "0", ClampMax = "10000000"))
	FChaosOutfitAssetWeightedValue VertexSpringCompressionStiffness = { true, 100.f, 100.f, TEXT("VertexSpringCompressionStiffness") };

	/** Spring damping ratio, 0 for no damping and 1 for critical damping. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Spring Properties", Meta = (UIMin = "0", UIMax = "10", ClampMin = "0", ClampMax = "1000"))
	FChaosOutfitAssetWeightedValue VertexSpringDamping = { true, 0.f, 0.f, TEXT("VertexSpringDamping") };
};
