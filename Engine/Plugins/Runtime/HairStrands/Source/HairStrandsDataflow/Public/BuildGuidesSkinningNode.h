// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "GroomAsset.h"
#include "ChaosLog.h"
#include "Dataflow/DataflowCore.h"

#include "BuildGuidesSkinningNode.generated.h"

/** Build the guides skinning by transfering the indices weights from a skelmesh */
USTRUCT(meta = (DataflowGroom))
struct FBuildGuidesSkinningDataflowNode : public FDataflowNode
{
	GENERATED_BODY()
	
	DATAFLOW_NODE_DEFINE_INTERNAL(FBuildGuidesSkinningDataflowNode, "TransferSkinWeights", "Groom", "")
	DATAFLOW_NODE_RENDER_TYPE("GuidesRender", FName("FGroomCollection"), "Collection")

public:
	
	FBuildGuidesSkinningDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid())
	: FDataflowNode(InParam, InGuid)
	{
		RegisterInputConnection(&Collection);
		RegisterOutputConnection(&Collection, &Collection);
	}

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	/** Managed array collection to be used to store datas */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DisplayName = "Collection", DataflowPassthrough  = "Collection"))
	FManagedArrayCollection Collection;

	/** SkeletalMesh used to transfer the skinning weights. Will be stored onto the groom asset */
	UPROPERTY(EditAnywhere, Category="Skinning")
	TObjectPtr<USkeletalMesh> SkeletalMesh = nullptr;

	/** LOD used to transfer the weights */
	UPROPERTY(EditAnywhere, Category="Skinning", meta = (DisplayName = "LOD Index"))
	int32 LODIndex = 0;
	
	/** Group index on which the dats will be transfered. -1 will transfer on all the groups */
	UPROPERTY(EditAnywhere, Category="Groups", meta = (DisplayName = "Group Index"))
	int32 GroupIndex = INDEX_NONE;

	/** The relative transform between the skeletal mesh and the groom asset. */
	UPROPERTY(EditAnywhere, Category = "Skinning")
	FTransform RelativeTransform;
};

