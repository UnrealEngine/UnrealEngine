// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosOutfitAsset/OutfitAssetWeightedValue.h"
#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "SimulationOutfitVertexFaceSpringConfigNode.generated.h"

class UChaosOutfit;

// TODO: The construction method enum, the construction set and the weighted values mirror the cloth vertex face spring node's, share them once a common config node module exists

/** Method for generating springs between the source piece vertices and the target piece faces. */
UENUM()
enum struct EChaosOutfitAssetVertexFaceSpringConstructionMethod
{
	// For each source vertex, connect the closest point on the target faces
	SourceToClosestTarget,
	// For each source vertex, shoot a ray along its normal and connect the hit target face
	SourceToRayIntersectionTarget,
	// For each source vertex, connect all target faces within a radius
	AllWithinRadius,
	// Tetrahedralize the source vertices and target faces together and connect the vertex-face pairs sharing a tetrahedron
	Tetrahedralize,
};

/** A source vertex selection and a target face selection to tie together, each found on a different piece of the Outfit, and the method used to pair them. */
USTRUCT()
struct FChaosOutfitAssetVertexFaceSpringConstructionSet
{
	GENERATED_USTRUCT_BODY()

	/** Vertex selection of the source piece. At each LOD where it exists, exactly one piece must have it. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction")
	FString SourceVertexSelection = TEXT("SourceVertices");

	/** Face selection of the target piece. At each LOD where it exists, exactly one other piece must have it. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction")
	FString TargetFaceSelection = TEXT("TargetFaces");

	/** Construction method used to connect the two selections. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction")
	EChaosOutfitAssetVertexFaceSpringConstructionMethod ConstructionMethod = EChaosOutfitAssetVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget;

	/** Shoot the ray against the source vertex normal. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction", Meta = (EditCondition = "ConstructionMethod == EChaosOutfitAssetVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget", EditConditionHides))
	bool bFlipRayNormal = false;

	/** Maximum ray length for the intersection test. The LOD 0 rays are drawn in the viewport when the node is selected or pinned. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction", Meta = (EditCondition = "ConstructionMethod == EChaosOutfitAssetVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget", EditConditionHides, ClampMin = "0", UIMax = "100"))
	float MaxRayLength = 100.f;

	/** Search radius around each source vertex. The LOD 0 search spheres are drawn in the viewport when the node is selected or pinned. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction", Meta = (EditCondition = "ConstructionMethod == EChaosOutfitAssetVertexFaceSpringConstructionMethod::AllWithinRadius", EditConditionHides, ClampMin = "0", UIMax = "100"))
	float Radius = 2.f;

	/** Skip the pairs where the vertex is coplanar with the face. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction", Meta = (EditCondition = "ConstructionMethod == EChaosOutfitAssetVertexFaceSpringConstructionMethod::Tetrahedralize", EditConditionHides))
	bool bSkipZeroVolumeTets = false;
};

/**
 * Add vertex-face springs, or one sided vertex-face repulsion constraints, between pieces of an Outfit and set their simulation properties.
 * Each construction set names a source vertex selection and a target face selection, each found on exactly one piece at each LOD where it exists, and ties each source vertex to a point on a target face.
 * Author the selections (and optional weight maps) on the cloth assets before they are added to the Outfit, sharing the names through a Dataflow variable.
 * Constraints are stored at the Outfit level and applied by the solver between the two pieces' simulation meshes.
 */
USTRUCT(Meta = (Experimental, DataflowOutfit))
struct FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode, "SimulationOutfitVertexFaceSpringConfig", "Outfit", "Outfit Simulation Vertex Face Spring")

public:
	FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual TArray<UE::Dataflow::FPin> AddPins() override;
	virtual bool CanAddPin() const override { return true; }
	virtual bool CanRemovePin() const override { return ConstructionSets.Num() > NumInitialConstructionSets; }
	virtual TArray<UE::Dataflow::FPin> GetPinsToRemove() const override;
	virtual void OnPinRemoved(const UE::Dataflow::FPin& Pin) override;
	virtual void PostSerialize(const FArchive& Ar) override;
#if WITH_EDITOR
	virtual bool CanDebugDraw() const override;
	virtual bool CanDebugDrawViewMode(const FName& ViewModeName) const override;
	virtual void DebugDraw(UE::Dataflow::FContext& Context, IDataflowDebugDrawInterface& DataflowRenderingInterface, const FDebugDrawParameters& DebugDrawParameters) const override;
#endif
	//~ End FDataflowNode interface

	UE::Dataflow::TConnectionReference<FString> GetSourceConnectionReference(int32 Index) const;
	UE::Dataflow::TConnectionReference<FString> GetTargetConnectionReference(int32 Index) const;

	static constexpr int32 NumRequiredInputs = 5;  // Non construction set inputs
	static constexpr int32 NumInitialConstructionSets = 1;

	/** The Outfit to add the constraints to. */
	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Outfit"))
	TObjectPtr<const UChaosOutfit> Outfit;

	/** The Outfit cross cloth collections holding the constraints, one per LOD, for inspection. */
	UPROPERTY(Meta = (DataflowOutput))
	TArray<FManagedArrayCollection> CrossClothCollections;

	/** Pairs of selections to tie together. Add pins to the node to add construction sets. */
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Outfit Vertex Face Spring Construction", Meta = (SkipInDisplayNameChain))
	TArray<FChaosOutfitAssetVertexFaceSpringConstructionSet> ConstructionSets;

	/** Create one sided repulsion constraints, pushing the vertex away from the face when closer than the rest distance, instead of springs. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction")
	bool bUseTetRepulsionConstraints = false;

	/** Compute the rest lengths from the thickness maps instead of the distance between the rest positions. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction")
	bool bUseThicknessMap = false;

	/** Thickness of each piece, the rest length is the sum of the source vertex thickness and of the target point thickness. Each piece reads its own map, a piece without the map uses Low. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction", Meta = (UIMin = "0", UIMax = "10", ClampMin = "0", ClampMax = "1000", EditCondition = "bUseThicknessMap"))
	FChaosOutfitAssetWeightedValue Thickness = { false, 0.5f, 0.5f, TEXT("SpringThickness") };

	/** Scale applied to the rest lengths of the springs. A value of 1 preserves the distance between the two rest collections. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Construction", Meta = (ClampMin = "0", UIMax = "10", EditCondition = "!bUseThicknessMap"))
	float RestLengthScale = 1.f;

	/**
	 * Optional name of the constraint set created by this node, unique among the vertex face spring nodes of the Outfit.
	 * A named set registers its properties with an "_<SetName>" suffix, e.g. "VertexFaceSpringExtensionStiffness_<SetName>".
	 */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Properties")
	FString ConstraintSetName;

	// Weight maps are looked up by name on both pieces: each spring uses the mean of its two end point weights when both pieces have the map, the one side's weight when only one piece has it, and Low when neither does.
	// The values are baked at construction time, so the Animatable flag has no effect yet.

	/** Spring stiffness applied when the spring is longer than its rest length. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Properties", Meta = (UIMin = "0", UIMax = "10000", ClampMin = "0", ClampMax = "10000000", EditCondition = "!bUseTetRepulsionConstraints", EditConditionHides))
	FChaosOutfitAssetWeightedValue VertexFaceSpringExtensionStiffness = { true, 100.f, 100.f, TEXT("VertexFaceSpringExtensionStiffness") };

	/** Spring stiffness applied when the spring is shorter than its rest length. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Properties", Meta = (UIMin = "0", UIMax = "10000", ClampMin = "0", ClampMax = "10000000", EditCondition = "!bUseTetRepulsionConstraints", EditConditionHides))
	FChaosOutfitAssetWeightedValue VertexFaceSpringCompressionStiffness = { true, 100.f, 100.f, TEXT("VertexFaceSpringCompressionStiffness") };

	/** Spring damping ratio, 0 for no damping and 1 for critical damping. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Properties", Meta = (UIMin = "0", UIMax = "10", ClampMin = "0", ClampMax = "1000", EditCondition = "!bUseTetRepulsionConstraints", EditConditionHides))
	FChaosOutfitAssetWeightedValue VertexFaceSpringDamping = { true, 0.f, 0.f, TEXT("VertexFaceSpringDamping") };

	/** Stiffness of the repulsion constraints, as a fraction of the full correction applied per iteration. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Properties", Meta = (ClampMin = "0", ClampMax = "1", EditCondition = "bUseTetRepulsionConstraints", EditConditionHides))
	float VertexFaceRepulsionStiffness = 0.5f;

	/** Maximum number of repulsion passes per iteration, the passes stop early once no constraint is active. */
	UPROPERTY(EditAnywhere, Category = "Outfit Vertex Face Spring Properties", Meta = (ClampMin = "1", UIMax = "5", EditCondition = "bUseTetRepulsionConstraints", EditConditionHides))
	int32 VertexFaceMaxRepulsionIters = 1;
};
