// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothCollectionToDynamicMeshNode.h"
#include "ChaosClothAsset/ClothPatternToDynamicMesh.h"
#include "ChaosClothAsset/ClothPatternToDynamicMeshMappingSupport.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Materials/MaterialInterface.h"
#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothCollectionToDynamicMeshNode)

#define LOCTEXT_NAMESPACE "FChaosClothAssetCollectionToDynamicMeshNode"

FChaosClothAssetCollectionToDynamicMeshNode::FChaosClothAssetCollectionToDynamicMeshNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&SimDynamicMesh);
	RegisterOutputConnection(&RenderDynamicMesh);
	RegisterOutputConnection(&RenderMaterials);
}

void FChaosClothAssetCollectionToDynamicMeshNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Geometry;
	using namespace UE::Chaos::ClothAsset;

	if (Out->IsA(&SimDynamicMesh))
	{
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
		FCollectionClothConstFacade ClothFacade(ClothCollection);
		if (ClothFacade.IsValid())
		{
			TObjectPtr<UDynamicMesh> NewMesh = NewObject<UDynamicMesh>();
			NewMesh->Reset();
			FDynamicMesh3& DynamicMesh = NewMesh->GetMeshRef();
			FClothPatternToDynamicMesh Converter;
			Converter.Convert(ClothCollection, INDEX_NONE, EClothPatternVertexType::Sim3D, DynamicMesh);
			SetValue(Context, NewMesh, &SimDynamicMesh);
			return;
		}

		SetValue(Context, TObjectPtr<UDynamicMesh>(NewObject<UDynamicMesh>()), &SimDynamicMesh);
	}
	if (Out->IsA(&RenderDynamicMesh) || Out->IsA(&RenderMaterials))
	{
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
		FCollectionClothConstFacade ClothFacade(ClothCollection);
		if (ClothFacade.IsValid())
		{
			TObjectPtr<UDynamicMesh> NewMesh = NewObject<UDynamicMesh>();
			NewMesh->Reset();
			FDynamicMesh3& DynamicMesh = NewMesh->GetMeshRef();
			FClothPatternToDynamicMesh Converter;
			Converter.Convert(ClothCollection, INDEX_NONE, EClothPatternVertexType::Render, DynamicMesh);
			SetValue(Context, NewMesh, &RenderDynamicMesh);

			TArray<TObjectPtr<UMaterialInterface>> OutMaterials;
			const TConstArrayView<FString> RenderMaterialPathNames = ClothFacade.GetRenderMaterialPathName();
			OutMaterials.Reserve(RenderMaterialPathNames.Num());
			for (int32 RenderPatternIndex = 0; RenderPatternIndex < RenderMaterialPathNames.Num(); ++RenderPatternIndex)
			{
				const FString& RenderMaterialPathName = RenderMaterialPathNames[RenderPatternIndex];
				OutMaterials.Add(LoadObject<UMaterialInterface>((UObject*)GetTransientPackage(), *RenderMaterialPathName, nullptr, LOAD_None, nullptr));
			}
			SetValue(Context, OutMaterials, &RenderMaterials);
			return;
		}

		SetValue(Context, TObjectPtr<UDynamicMesh>(NewObject<UDynamicMesh>()), &RenderDynamicMesh);
		SetValue(Context, TArray<TObjectPtr<UMaterialInterface>>(), &RenderMaterials);
	}
}

FChaosClothAssetUpdateClothFromDynamicMeshNode::FChaosClothAssetUpdateClothFromDynamicMeshNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&DynamicMesh);
	RegisterOutputConnection(&Collection, &Collection);
}

void FChaosClothAssetUpdateClothFromDynamicMeshNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;

		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
		FCollectionClothFacade ClothFacade(ClothCollection);
		if (ClothFacade.IsValid())
		{
			if (const TObjectPtr<const UDynamicMesh> InMesh = GetValue(Context, &DynamicMesh))
			{
				const UE::Geometry::FDynamicMesh3& DynMesh = InMesh->GetMeshRef();
				FClothPatternToDynamicMeshMappingSupport ClothMapping(DynMesh);

				if (bCopyToRenderPositions)
				{
					TArrayView<FVector3f> RenderPositions = ClothFacade.GetRenderPosition();
					for (int32 VertexID : DynMesh.VertexIndicesItr())
					{
						const int32 RenderMeshID = ClothMapping.GetOriginalVertexID(VertexID);
						if (RenderPositions.IsValidIndex(RenderMeshID))
						{
							RenderPositions[RenderMeshID] = FVector3f(DynMesh.GetVertexRef(VertexID));
						}
					}
				}
				if (bCopyToSim3DPositions)
				{
					TArrayView<FVector3f> SimPositions = ClothFacade.GetSimPosition3D();
					for (int32 VertexID : DynMesh.VertexIndicesItr())
					{
						const int32 SimMeshID = ClothMapping.GetOriginalVertexID(VertexID);
						if (SimPositions.IsValidIndex(SimMeshID))
						{
							SimPositions[SimMeshID] = FVector3f(DynMesh.GetVertexRef(VertexID));
						}
					}
				}
				if (bCopyUVsToSim2DPositions)
				{
					if (const UE::Geometry::FDynamicMeshAttributeSet* const AttributeSet = DynMesh.Attributes())
					{
						if (const UE::Geometry::FDynamicMeshUVOverlay* const UVOverlay = AttributeSet->GetUVLayer(UVChannelIndex))
						{
							TArrayView<FVector2f> SimPositions = ClothFacade.GetSimPosition2D();
							const int32 NumSimVertices3D = ClothFacade.GetNumSimVertices3D();
							TConstArrayView<FIntVector> SimIndices2D = ClothFacade.GetSimIndices2D();
							TConstArrayView<FIntVector> SimIndices3D = ClothFacade.GetSimIndices3D();
							for (int32 VertexID : DynMesh.VertexIndicesItr())
							{
								const int32 SimMeshVertID = ClothMapping.GetOriginalVertexID(VertexID);
								if (SimMeshVertID >= 0 && SimMeshVertID < NumSimVertices3D)
								{
									UVOverlay->EnumerateVertexElements(VertexID,
										[&SimPositions, &SimIndices2D, &SimIndices3D, &ClothMapping, SimMeshVertID](int32 TriangleID, int32 ElementID, const FVector2f& UVValue)->bool
										{
											const int32 SimMeshTriID = ClothMapping.GetOriginalTriangleID(TriangleID);
											if (SimIndices3D.IsValidIndex(SimMeshTriID))
											{
												const FIntVector& Index3D = SimIndices3D[SimMeshTriID];
												const FIntVector& Index2D = SimIndices2D[SimMeshTriID];
												for (int32 LocalIndex = 0; LocalIndex < 3; ++LocalIndex)
												{
													if (Index3D[LocalIndex] == SimMeshVertID)
													{
														if (SimPositions.IsValidIndex(Index2D[LocalIndex]))
														{
															SimPositions[Index2D[LocalIndex]] = UVValue;
														}
														break;
													}
												}
											}
											return true;
										});
								}
							}
						}
					}
				}
			}
		}
		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
