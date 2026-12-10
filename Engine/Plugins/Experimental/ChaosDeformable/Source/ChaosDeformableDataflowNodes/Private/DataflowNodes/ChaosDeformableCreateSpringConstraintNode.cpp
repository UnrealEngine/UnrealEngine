// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableCreateSpringConstraintNode.h"
#include "Chaos/HierarchicalSpatialHash.h"
#include "Chaos/TriangleCollisionPoint.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosOutfitAsset/OutfitCrossClothSprings.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"
#include "Misc/ScopeExit.h"
#include "ChaosFlesh/FleshCollectionUtility.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableCreateSpringConstraintNode)

#define LOCTEXT_NAMESPACE "ChaosDeformableCreateSpringConstraintNode"

FChaosDeformableCreateSpringConstraintNode::FChaosDeformableCreateSpringConstraintNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&DeformableCollections);
	RegisterInputConnection(&SourceAsset);
	RegisterInputConnection(&TargetAsset);
	RegisterOutputConnection(&DeformableCollections, &DeformableCollections);
}

static void AddCollectionsAndGuidsCloth(TObjectPtr<UChaosClothAssetBase> InClothAssetBase,
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>>& OutCollections,
	TArray<FGuid>& OutGuids,
	TArray<EChaosDeformablePieceAssetType>& OutAssetTypes)
{
	for (int32 ModelIdx = 0; ModelIdx < InClothAssetBase->GetNumSimulationModels(); ++ModelIdx)
	{
		OutCollections.Add(InClothAssetBase->GetCollections(ModelIdx));
		OutGuids.Add(InClothAssetBase->GetAssetGuid(ModelIdx));
		OutAssetTypes.Add(EChaosDeformablePieceAssetType::Cloth);
	}
}

static void AddCollectionsAndGuidsFlesh(TObjectPtr<UFleshAsset> InFleshAsset,
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>>& OutCollections,
	TArray<FGuid>& OutGuids,
	TArray<EChaosDeformablePieceAssetType>& OutAssetTypes)
{
	OutCollections.Add(TArray<TSharedRef<const FManagedArrayCollection>>({ InFleshAsset->GetFleshCollection().ToSharedRef() }));
	OutGuids.Add(InFleshAsset->GetAssetGuid());
	OutAssetTypes.Add(EChaosDeformablePieceAssetType::Flesh);
}

static void AddCollectionsAndGuidsDeformable(TObjectPtr<UDeformableAsset> InDeformableAsset,
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>>& OutCollections,
	TArray<FGuid>& OutGuids,
	TArray<EChaosDeformablePieceAssetType>& OutAssetTypes)
{
	for (int32 ModelIdx = 0; ModelIdx < InDeformableAsset->GetNumSimulationModels(); ++ModelIdx)
	{
		OutCollections.Add(InDeformableAsset->GetCollections(ModelIdx));
		OutGuids.Add(InDeformableAsset->GetAssetGuid(ModelIdx));
		OutAssetTypes.Add(InDeformableAsset->GetAssetType(ModelIdx));
	}
}

static void AddCollectionsAndGuids(const FDeformableSupportedAssetOrArrayType& InAsset,
	TArray<TArray<TSharedRef<const FManagedArrayCollection>>>& OutCollections,
	TArray<FGuid>& OutGuids,
	TArray<EChaosDeformablePieceAssetType>& OutAssetTypes)
{
	if (!InAsset.IsArray())
	{
		if (TObjectPtr<UChaosClothAssetBase> InClothAssetBase = InAsset.Get<UChaosClothAssetBase>())
		{
			AddCollectionsAndGuidsCloth(InClothAssetBase, OutCollections, OutGuids, OutAssetTypes);
		}
		else if (TObjectPtr<UFleshAsset> InFleshAsset = InAsset.Get<UFleshAsset>())
		{
			AddCollectionsAndGuidsFlesh(InFleshAsset, OutCollections, OutGuids, OutAssetTypes);
		}
		else if (TObjectPtr<UDeformableAsset> InDeformableAsset = InAsset.Get<UDeformableAsset>())
		{
			AddCollectionsAndGuidsDeformable(InDeformableAsset, OutCollections, OutGuids, OutAssetTypes);
		}
	}
	else
	{
		const TArray<TObjectPtr<UChaosClothAssetBase>>& InClothAssetBaseArray = InAsset.GetArray<UChaosClothAssetBase>();
		for (int32 ElementIndex = 0; ElementIndex < InClothAssetBaseArray.Num(); ++ElementIndex)
		{
			AddCollectionsAndGuidsCloth(InClothAssetBaseArray[ElementIndex], OutCollections, OutGuids, OutAssetTypes);
		}
		const TArray<TObjectPtr<UFleshAsset>>& InFleshAssetArray = InAsset.GetArray<UFleshAsset>();
		for (int32 ElementIndex = 0; ElementIndex < InFleshAssetArray.Num(); ++ElementIndex)
		{
			AddCollectionsAndGuidsFlesh(InFleshAssetArray[ElementIndex], OutCollections, OutGuids, OutAssetTypes);
		}
		const TArray<TObjectPtr<UDeformableAsset>>& InDeformableAssetArray = InAsset.GetArray<UDeformableAsset>();
		for (int32 ElementIndex = 0; ElementIndex < InDeformableAssetArray.Num(); ++ElementIndex)
		{
			AddCollectionsAndGuidsDeformable(InDeformableAssetArray[ElementIndex], OutCollections, OutGuids, OutAssetTypes);
		}
	}
}

static TArray<Chaos::TVec3<int32>> FIntVectorToTVec3(TConstArrayView<FIntVector> InIndices)
{
	TArray<Chaos::TVec3<int32>> OutIndices;
	OutIndices.SetNum(InIndices.Num());
	for (int32 TriangleIdx = 0; TriangleIdx < InIndices.Num(); ++TriangleIdx)
	{
		OutIndices[TriangleIdx] = Chaos::TVec3<int32>(
			InIndices[TriangleIdx][0],
			InIndices[TriangleIdx][1],
			InIndices[TriangleIdx][2]);
	}
	return OutIndices;
}

static void GetDataFromCollection(const TSharedRef<const FManagedArrayCollection>& InCollection, const EChaosDeformablePieceAssetType InAssetType,
	TConstArrayView<FVector3f>& OutVertices, TConstArrayView<FIntVector3>& OutIndices)
{
	if (InAssetType == EChaosDeformablePieceAssetType::Cloth)
	{
		UE::Chaos::ClothAsset::FCollectionClothConstFacade ClothFacade(InCollection);
		OutVertices = ClothFacade.GetSimPosition3D();
		OutIndices = ClothFacade.GetSimIndices3D();
	}
	else if (InAssetType == EChaosDeformablePieceAssetType::Flesh)
	{
		GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(InCollection.Get());
		OutVertices = TConstArrayView<FVector3f>(MeshFacade.VertexAttribute.Get().GetData(), MeshFacade.VertexAttribute.Num());
		OutIndices = TConstArrayView<FIntVector3>(MeshFacade.IndicesAttribute.Get().GetData(), MeshFacade.IndicesAttribute.Num());
	}
}

void FChaosDeformableCreateSpringConstraintNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&DeformableCollections))
	{
		TArray<FManagedArrayCollection> InDeformableCollections = GetValue(Context, &DeformableCollections);
		FDeformableSupportedAssetOrArrayType InSourceAsset = GetValue(Context, &SourceAsset);
		FDeformableSupportedAssetOrArrayType InTargetAsset = GetValue(Context, &TargetAsset);
		TArray<TArray<TSharedRef<const FManagedArrayCollection>>> SourceCollections, TargetCollections;
		TArray<FGuid> SourceGuids, TargetGuids;
		TArray<EChaosDeformablePieceAssetType> SourceAssetTypes, TargetAssetTypes;
		AddCollectionsAndGuids(InSourceAsset, SourceCollections, SourceGuids, SourceAssetTypes);
		AddCollectionsAndGuids(InTargetAsset, TargetCollections, TargetGuids, TargetAssetTypes);

		if (SourceCollections.Num() > 0 && TargetCollections.Num() > 0)
		{
			// Same-LOD pairs only: matched LOD count = min over every participant, so a single-LOD flesh limits constraints to LOD 0
			int32 NumMatchedLODs = INT32_MAX;
			for (int32 SourceAssetIdx = 0; SourceAssetIdx < SourceCollections.Num(); ++SourceAssetIdx)
			{
				NumMatchedLODs = FMath::Min(NumMatchedLODs, SourceCollections[SourceAssetIdx].Num());
			}
			for (int32 TargetAssetIdx = 0; TargetAssetIdx < TargetCollections.Num(); ++TargetAssetIdx)
			{
				NumMatchedLODs = FMath::Min(NumMatchedLODs, TargetCollections[TargetAssetIdx].Num());
			}
			// Each LOD's constraints land in that LOD's collection; the set's LOD is implicit in the array index
			InDeformableCollections.SetNum(FMath::Max(InDeformableCollections.Num(), NumMatchedLODs));
			for (int32 LOD = 0; LOD < NumMatchedLODs; ++LOD)
			{
				// Sets authored like the outfit cross cloth springs: one vertex-face set per piece pair, GUID tagged, indices local to each piece, stiffness as set properties
				const TSharedRef<FManagedArrayCollection> SpringCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InDeformableCollections[LOD]));
				ON_SCOPE_EXIT { InDeformableCollections[LOD] = MoveTemp(*SpringCollection); };
				TArray<TArray<FVector3f>> CompactTargetVerticesArray;
				TArray<TArray<int32>> OldToNewVertexMapArray;
				CompactTargetVerticesArray.SetNum(TargetCollections.Num());
				OldToNewVertexMapArray.SetNum(TargetCollections.Num());
				for (int32 TargetAssetIdx = 0; TargetAssetIdx < TargetCollections.Num(); ++TargetAssetIdx)
				{
					const TSharedRef<const FManagedArrayCollection>& TargetCollectionLOD = TargetCollections[TargetAssetIdx][LOD];
					TConstArrayView<FVector3f> TargetVertices;
					TConstArrayView<FIntVector3> TargetIndices;
					GetDataFromCollection(TargetCollectionLOD, TargetAssetTypes[TargetAssetIdx], TargetVertices, TargetIndices);
					TArray<FIntVector3> CompactTargetIndices;
					OldToNewVertexMapArray[TargetAssetIdx] = ChaosFlesh::CompactSurfaceVertices(TArray<FVector3f>(TargetVertices), TArray<FIntVector3>(TargetIndices), CompactTargetVerticesArray[TargetAssetIdx], CompactTargetIndices);
				}
				for (int32 SourceAssetIdx = 0; SourceAssetIdx < SourceCollections.Num(); ++SourceAssetIdx)
				{
					const TSharedRef<const FManagedArrayCollection>& SourceCollectionLOD = SourceCollections[SourceAssetIdx][LOD];
					const FGuid SourceAssetGuid = SourceGuids[SourceAssetIdx];
					TConstArrayView<FVector3f> SourceVertices;
					TConstArrayView<FIntVector3> SourceIndices;
					GetDataFromCollection(SourceCollectionLOD, SourceAssetTypes[SourceAssetIdx], SourceVertices, SourceIndices);
					Chaos::FTriangleMesh TriangleMesh;
					TriangleMesh.Init(FIntVectorToTVec3(SourceIndices));
					Chaos::FTriangleMesh::TSpatialHashType<Chaos::FReal> SpatialHash;
					TArray<Chaos::TVec3<Chaos::FReal>> SourceVerticesTVec3;
					SourceVerticesTVec3.SetNum(SourceVertices.Num());
					for (int32 VertexIdx = 0; VertexIdx < SourceVertices.Num(); ++VertexIdx)
					{
						SourceVerticesTVec3[VertexIdx] = Chaos::TVec3<Chaos::FReal>(SourceVertices[VertexIdx]);
					}
					TConstArrayView<Chaos::TVec3<Chaos::FReal>> ConstArrayViewVertex(SourceVerticesTVec3);
					TriangleMesh.BuildSpatialHash(ConstArrayViewVertex, SpatialHash, Chaos::FReal(SearchRadius));

					for (int32 TargetAssetIdx = 0; TargetAssetIdx < TargetCollections.Num(); ++TargetAssetIdx)
					{
						const FGuid TargetAssetGuid = TargetGuids[TargetAssetIdx];
						TArray<TArray<int32>> SpringSourceIndices;
						TArray<TArray<float>> SpringSourceWeights;
						TArray<TArray<int32>> SpringTargetIndices;
						TArray<TArray<float>> SpringTargetWeights;
						TArray<float> SpringLengths;
						for (int32 CompactTargetVertexIdx = 0; CompactTargetVertexIdx < CompactTargetVerticesArray[TargetAssetIdx].Num(); ++CompactTargetVertexIdx)
						{
							const int32 TargetVertexIdx = OldToNewVertexMapArray[TargetAssetIdx][CompactTargetVertexIdx];
							TArray<Chaos::TTriangleCollisionPoint<Chaos::FReal>> Result;
							if (TriangleMesh.PointClosestTriangleQuery(SpatialHash, ConstArrayViewVertex,
								TargetVertexIdx, Chaos::TVec3<Chaos::FReal>(CompactTargetVerticesArray[TargetAssetIdx][CompactTargetVertexIdx]), Chaos::FReal(SearchRadius) / 2.f, Chaos::FReal(SearchRadius) / 2.f,
								[](const int32 PointIndex, const int32 TriangleIndex)->bool
								{
									return true; //TODO: filter vertex selection for broad phase test
								},
								Result))
							{
								for (const Chaos::TTriangleCollisionPoint<Chaos::FReal>& CollisionPoint : Result)
								{
									const FIntVector3& Triangle = SourceIndices[CollisionPoint.Indices[1]];
									const FVector3f TriangleWeights((float)CollisionPoint.Bary[1], (float)CollisionPoint.Bary[2], (float)CollisionPoint.Bary[3]);  // Convention: Bary[0] point, Bary[1:3] triangle
									SpringSourceIndices.Add({ Triangle[0], Triangle[1], Triangle[2] });
									SpringSourceWeights.Add({ TriangleWeights[0], TriangleWeights[1], TriangleWeights[2] });
									SpringTargetIndices.Add({ TargetVertexIdx });
									SpringTargetWeights.Add({ 1.f });
									// Zero rest length springs store a zero length, the others the authored distance
									const FVector3f SourcePoint = TriangleWeights[0] * SourceVertices[Triangle[0]] + TriangleWeights[1] * SourceVertices[Triangle[1]] + TriangleWeights[2] * SourceVertices[Triangle[2]];
									SpringLengths.Add(bUseZeroRestLengthSprings ? 0.f : FVector3f::Distance(SourcePoint, CompactTargetVerticesArray[TargetAssetIdx][CompactTargetVertexIdx]));
								}
							}
						}
						if (SpringLengths.Num())
						{
							using UE::Chaos::OutfitAsset::FOutfitCrossClothSprings;
							// Vertex-face springs point from the target vertex to the source face; one uniform stiffness, Low = High so the per-spring scale has no effect
							FOutfitCrossClothSprings::FSpringSetProperties Properties;
							Properties.ExtensionStiffness = FVector2f(SpringStiffness);
							Properties.CompressionStiffness = FVector2f(SpringStiffness);
							Properties.ExtensionStiffnessScales.Init(1.f, SpringLengths.Num());
							Properties.CompressionStiffnessScales.Init(1.f, SpringLengths.Num());
							Properties.DampingRatioScales.Init(1.f, SpringLengths.Num());
							const FString SetName = FString::Printf(TEXT("Deformable%d"), FOutfitCrossClothSprings::GetNumSpringSets(*SpringCollection));  // Unique, sets sharing a name share their properties
							const int32 SetIndex = FOutfitCrossClothSprings::AddSpringSet(SpringCollection, FOutfitCrossClothSprings::ESpringType::VertexFaceSpring, SetName,
								{ TargetAssetGuid, SpringTargetIndices, SpringTargetWeights },
								{ SourceAssetGuid, SpringSourceIndices, SpringSourceWeights },
								SpringLengths, Properties);
							if (SetIndex != INDEX_NONE && bAllowSliding)
							{
								const FString ConstraintSetName = FOutfitCrossClothSprings::MakeConstraintSetName(FOutfitCrossClothSprings::ESpringType::VertexFaceSpring, SetName);
								Chaos::Softs::FCollectionPropertyMutableFacade PropertyFacade(SpringCollection);
								PropertyFacade.AddValue(FName(Chaos::FDeformableCrossAssetConstraints::IsAnisotropicPropertyName +
									Chaos::Softs::FEmbeddedSpringBaseFacade::GetConstraintSetNameSuffix(ConstraintSetName, Chaos::Softs::FXPBDVertexFaceConstraints::ConstraintNameBase)), true);
							}
						}
					}
				}
			}
			SetValue(Context, MoveTemp(InDeformableCollections), &DeformableCollections);
			return;
		}
		SafeForwardInput(Context, &DeformableCollections, &DeformableCollections);
	}
}

#undef LOCTEXT_NAMESPACE
