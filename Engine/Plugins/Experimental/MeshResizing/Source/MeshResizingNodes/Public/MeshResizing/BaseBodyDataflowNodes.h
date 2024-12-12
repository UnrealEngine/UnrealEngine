// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowEngine.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMeshProcessor.h"

#include "BaseBodyDataflowNodes.generated.h"

class USkeletalMesh;
class UDynamicMesh;
class UMaterialInterface;

/**
 *
 * Converts a SkeletalMesh into a DynamicMesh with Imported Vertex information
 *
 */
USTRUCT(meta = (MeshResizing))
struct FSkeletalMeshToMeshDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FSkeletalMeshToMeshDataflowNode, "SkeletalMeshToMesh", "Mesh|Utilities", "")
	DATAFLOW_NODE_RENDER_TYPE("SurfaceRender",FName("FDynamicMesh3"), {"Mesh", "MaterialArray"})

public:

	/** SkeletalMesh to convert */
	UPROPERTY(EditAnywhere, Category = "SkeletalMesh", meta = (DataflowInput));
	TObjectPtr<const USkeletalMesh> SkeletalMesh;

	/** Output mesh */
	UPROPERTY(meta = (DataflowOutput))
	TObjectPtr<UDynamicMesh> Mesh;

	/** Output materials */
	UPROPERTY(meta = (DataflowOutput))
	TArray<TObjectPtr<UMaterialInterface>> MaterialArray;

	FSkeletalMeshToMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid())
		: FDataflowNode(InParam, InGuid)
	{
		RegisterInputConnection(&SkeletalMesh);
		RegisterOutputConnection(&Mesh);
		RegisterOutputConnection(&MaterialArray);
	}

private:

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

	/** Specifies the LOD level to use */
	UPROPERTY(EditAnywhere, Category = "SkeletalMesh", meta = (DisplayName = "LOD Level"));
	int32 LODLevel = 0;

	/** Record ImportedVertices (if available) as NonManifold mapping data. This requires Editor-Only data.*/
	UPROPERTY(EditAnywhere, Category = "SkeletalMesh")
	bool bRecordImportedVertices = true;
};

namespace UE::MeshResizing
{
	void RegisterBaseBodyDataflowNodes();
}

