// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "DataflowNodes/DeformableAssetAnyType.h"

#include "ChaosDeformableCreateSpringConstraintNode.generated.h"


/**
 * Add spring constraint data between assets to the input managed array collection
 * Create a new managed array collection if no input managed array collection is given
 */
USTRUCT(Meta = (Experimental, DataflowDeformable))
struct FChaosDeformableCreateSpringConstraintNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableCreateSpringConstraintNode, "DeformableCreateSpringConstraint", "Deformable", "Deformable Spring")

public:
	FChaosDeformableCreateSpringConstraintNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	/** The per-LOD ManagedArrayCollections to store constraint data on; each LOD's constraints land in its own entry. */
	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "DeformableCollections"))
	TArray<FManagedArrayCollection> DeformableCollections;

	/** Source asset to create spring constraint on */
	UPROPERTY(Meta = (DataflowInput))
	FDeformableSupportedAssetOrArrayAnyType SourceAsset;

	/** Target asset to create spring constraint on */
	UPROPERTY(Meta = (DataflowInput))
	FDeformableSupportedAssetOrArrayAnyType TargetAsset;

	/** Spring stiffness, like the cloth spring stiffness: the Low and High values of the set's stiffness property. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "0.0"))
	float SpringStiffness = 100.f;

	/** Search radius for point-triangle pairs between asset surfaces. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (ClampMin = "0.0"))
	float SearchRadius = 0.f;

	/** if point-triangle spring constraints created are anisotropic and allow sliding along the triangle plane */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DisplayName = "Allow Sliding"))
	bool bAllowSliding = false;

	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (InlineEditConditionToggle))
	bool bZeroRestLengthEditable = false;

	/** if point-triangle spring constraints created are zero rest-length.
	* if true, this will cause point-triangle pair to stick together, as opposed to naturally separated by their rest state distance.*/
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DisplayName = "Use zero rest length springs", EditCondition = "bZeroRestLengthEditable"))
	bool bUseZeroRestLengthSprings = false;
};
