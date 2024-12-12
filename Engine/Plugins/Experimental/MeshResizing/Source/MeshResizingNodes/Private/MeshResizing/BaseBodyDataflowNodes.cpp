// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshResizing/BaseBodyDataflowNodes.h"
#include "Dataflow/DataflowCore.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/NonManifoldMappingSupport.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshLODModelToDynamicMesh.h"
#include "SkeletalMeshLODRenderDataToDynamicMesh.h"
#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BaseBodyDataflowNodes)

namespace UE::MeshResizing
{
	void RegisterBaseBodyDataflowNodes()
	{
		static const FLinearColor CDefaultNodeBodyTintColor = FLinearColor(0.f, 0.f, 0.f, 0.5f);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FSkeletalMeshToMeshDataflowNode);
	}
}

void FSkeletalMeshToMeshDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Mesh))
	{
		if (const USkeletalMesh* const InSkeletalMesh = GetValue(Context, &SkeletalMesh))
		{
			if (bRecordImportedVertices)
			{
#if WITH_EDITORONLY_DATA
				if (const FSkeletalMeshModel* const MeshModel = InSkeletalMesh->GetImportedModel())
				{
					if (MeshModel->LODModels.IsValidIndex(LODLevel))
					{
						const FSkeletalMeshLODModel* const SkeletalMeshLODModel = &MeshModel->LODModels[LODLevel];

						TObjectPtr<UDynamicMesh> NewMesh = NewObject<UDynamicMesh>();
						NewMesh->Reset();

						UE::Geometry::FDynamicMesh3& DynMesh = NewMesh->GetMeshRef();

						FSkeletalMeshLODModelToDynamicMesh Converter;
						Converter.Convert(SkeletalMeshLODModel, DynMesh);

						// Set ImportedVertices
						TArray<int32> VertexToImportedVertexIDMap;
						VertexToImportedVertexIDMap.SetNumUninitialized(DynMesh.VertexCount());
						check(DynMesh.VertexCount() == Converter.VertIDMap.Num());

						const TArray<int32>& LODModelToImportVertexMap = SkeletalMeshLODModel->MeshToImportVertexMap;
						
						for (int32 DynMeshVertexIdx = 0; DynMeshVertexIdx < DynMesh.VertexCount(); ++DynMeshVertexIdx)
						{
							const int32 LODModelVertexIdx = Converter.VertIDMap[DynMeshVertexIdx];
							const int32 ImportVertexIdx = LODModelToImportVertexMap[LODModelVertexIdx];
							VertexToImportedVertexIDMap[DynMeshVertexIdx] = ImportVertexIdx;
						}
						UE::Geometry::FNonManifoldMappingSupport::AttachNonManifoldVertexMappingData(VertexToImportedVertexIDMap, DynMesh);

						SetValue(Context, NewMesh, &Mesh);
						return;
					}
				}
#else
				// Add error message about how this doesn't work? TBH not sure what to do here because if you started with the imported vertices and now they're gone, everything down stream is going to be broken
#endif
			}
			else
			{
				if (const FSkeletalMeshRenderData* const RenderData = InSkeletalMesh->GetResourceForRendering())
				{
					if (RenderData->LODRenderData.IsValidIndex(LODLevel))
					{
						const FSkeletalMeshLODRenderData* const SkeletalMeshLODRenderData = &RenderData->LODRenderData[LODLevel];

						TObjectPtr<UDynamicMesh> NewMesh = NewObject<UDynamicMesh>();
						NewMesh->Reset();

						UE::Geometry::FDynamicMesh3& DynMesh = NewMesh->GetMeshRef();

						UE::Geometry::FSkeletalMeshLODRenderDataToDynamicMesh::ConversionOptions  ConversionOptions;
						UE::Geometry::FSkeletalMeshLODRenderDataToDynamicMesh::Convert(SkeletalMeshLODRenderData, InSkeletalMesh->GetRefSkeleton(), ConversionOptions, DynMesh);

						SetValue(Context, NewMesh, &Mesh);
						return;
					}
				}
			}
		}
		SetValue(Context, TObjectPtr<UDynamicMesh>(NewObject<UDynamicMesh>()), &Mesh);
	}
	else if (Out->IsA(&MaterialArray))
	{
		TArray<TObjectPtr<UMaterialInterface>> OutMaterials;
		if (const USkeletalMesh* const InSkeletalMesh = GetValue(Context, &SkeletalMesh))
		{
			const TArray<FSkeletalMaterial>& InMaterials = InSkeletalMesh->GetMaterials();
			OutMaterials.Reserve(InMaterials.Num());
			for (const FSkeletalMaterial& Material : InMaterials)
			{
				OutMaterials.Emplace(Material.MaterialInterface);
			}
		}
		SetValue(Context, OutMaterials, &MaterialArray);
	}
}
