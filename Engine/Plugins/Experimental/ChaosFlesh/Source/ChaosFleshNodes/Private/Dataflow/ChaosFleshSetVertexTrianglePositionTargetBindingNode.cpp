// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/ChaosFleshSetVertexTrianglePositionTargetBindingNode.h"

#include "Chaos/Utilities.h"
#include "Chaos/HierarchicalSpatialHash.h"
#include "Chaos/TriangleCollisionPoint.h"
#include "ChaosFlesh/ChaosFlesh.h"
#include "ChaosFlesh/ChaosFleshCollectionFacade.h"
#include "ChaosFlesh/TetrahedralCollection.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionPositionTargetFacade.h"
#include "GeometryCollection/Facades/CollectionCollisionFacade.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/InfoTypes.h"
#include "DynamicMesh/MeshNormals.h"
#include "Dataflow/ChaosFleshNodesUtility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosFleshSetVertexTrianglePositionTargetBindingNode)

void FSetVertexTrianglePositionTargetBindingDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);

		TUniquePtr<FFleshCollection> InFleshCollection(GetValue(Context, &Collection).NewCopy<FFleshCollection>());

		Chaos::FFleshCollectionFacade TetCollection(*InFleshCollection);
		if (TManagedArray<FVector3f>* Vertices = InCollection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup))
		{
			if (TManagedArray<FIntVector>* Indices = InCollection.FindAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup))
			{
				if (TetCollection.IsTetrahedronValid())
				{
					TArray<FVector3f> Vertex = TetCollection.Vertex.Get().GetConstArray();
					TetCollection.ComponentSpaceVertices(Vertex);
					GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(InCollection);
					TArray<int32> ComponentIndex = MeshFacade.GetGeometryGroupIndexArray();
					TArray<Chaos::TVector<float, 3>> IndicesPositions; 
					TArray<Chaos::TVector<int32, 3>> IndicesArray;
					for (int32 i = 0; i < Indices->Num(); i++)
					{
						Chaos::TVector<int32, 3> CurrentIndices(0);
						for (int32 j = 0; j < 3; j++) 
						{
							CurrentIndices[j] = (*Indices)[i][j];
						}
						if (CurrentIndices[0] != INDEX_NONE
							&& CurrentIndices[1] != INDEX_NONE
							&& CurrentIndices[2] != INDEX_NONE)
						{
							IndicesArray.Emplace(CurrentIndices);
						}
					}
					TArray<TArray<int32>> LocalIndex;
					TArray<TArray<int32>>* LocalIndexPtr = &LocalIndex;
					TArray<TArray<int>> GlobalIndex = Chaos::Utilities::ComputeIncidentElements(IndicesArray, LocalIndexPtr);
					int32 ActualParticleCount = 0;
					for (int32 l = 0; l < GlobalIndex.Num(); l++)
					{
						if (GlobalIndex[l].Num() > 0)
						{
							ActualParticleCount += 1;
						}
					}
					
					IndicesPositions.SetNum(ActualParticleCount);
					TArray<int32> IndicesMap;
					IndicesMap.SetNum(ActualParticleCount);
					int32 CurrentParticleIndex = 0;
					for (int32 i = 0; i < GlobalIndex.Num(); i++)
					{
						if (GlobalIndex[i].Num() > 0)
						{
							IndicesPositions[CurrentParticleIndex] = (*Vertices)[(*Indices)[GlobalIndex[i][0]][LocalIndex[i][0]]];
							IndicesMap[CurrentParticleIndex] = (*Indices)[GlobalIndex[i][0]][LocalIndex[i][0]];
							CurrentParticleIndex += 1;
						}
					}

					//Compute max bound and determine detection radius
					Chaos::TVec3<float> CoordMaxs(-FLT_MAX);
					Chaos::TVec3<float> CoordMins(FLT_MAX);
					for (int32 i = 0; i < Vertex.Num(); i++)
					{
						for (int32 j = 0; j < 3; j++)
						{
							if (Vertex[i][j] > CoordMaxs[j])
							{
								CoordMaxs[j] = Vertex[i][j];
							}
							if (Vertex[i][j] < CoordMins[j])
							{
								CoordMins[j] = Vertex[i][j];
							}
						}
					}
					Chaos::TVec3<float> CoordDiff = (CoordMaxs - CoordMins) * VertexRadiusRatio;
					Chaos::FReal SphereRadius = Chaos::FReal(FGenericPlatformMath::Max(CoordDiff[0], FGenericPlatformMath::Max(CoordDiff[1], CoordDiff[2])));
					
					if (IsConnected(&VertexSelection))
					{
						FDataflowVertexSelection InDataflowVertexSelection = GetValue<FDataflowVertexSelection>(Context, &VertexSelection);
						IndicesMap = InDataflowVertexSelection.AsArray();

					}

					GeometryCollection::Facades::FPositionTargetFacade PositionTargets(InCollection);
					PositionTargets.DefineSchema();
#if WITH_EDITOR
					TArray<float> MassRatioArray;
#endif 
					TArray<Chaos::TVec3<Chaos::FReal>> VertexTVec3;
					VertexTVec3.SetNum(Vertex.Num());
					for (int32 VertexIdx = 0; VertexIdx < Vertex.Num(); VertexIdx++)
					{
						VertexTVec3[VertexIdx] = Chaos::TVec3<Chaos::FReal>(Vertex[VertexIdx]);
					}
					Chaos::FTriangleMesh TriangleMesh;
					TriangleMesh.Init(IndicesArray);
					Chaos::FTriangleMesh::TSpatialHashType<Chaos::FReal> SpatialHash;
					TConstArrayView<Chaos::TVec3<Chaos::FReal>> ConstArrayViewVertex(VertexTVec3);
					TriangleMesh.BuildSpatialHash(ConstArrayViewVertex, SpatialHash, SphereRadius);
					for (int32 PointIndex: IndicesMap)
					{
						TArray<Chaos::TTriangleCollisionPoint<Chaos::FReal>> Result;
						if (TriangleMesh.PointClosestTriangleQuery(SpatialHash, ConstArrayViewVertex,
							PointIndex, VertexTVec3[PointIndex], SphereRadius / 2.f, SphereRadius / 2.f,
							[this, &ComponentIndex, &IndicesArray](const int32 PointIndex, const int32 TriangleIndex)->bool
							{
								return ComponentIndex[PointIndex] != ComponentIndex[IndicesArray[TriangleIndex][0]];
							},
							Result))
						{
							for (const Chaos::TTriangleCollisionPoint<Chaos::FReal>& CollisionPoint : Result)
							{
								GeometryCollection::Facades::FPositionTargetsData DataPackage;
								DataPackage.TargetIndex.Init(PointIndex, 1);
								DataPackage.TargetWeights.Init(1.f, 1);
								DataPackage.SourceWeights.Init(1.f, 3);
								DataPackage.SourceIndex.Init(-1, 3);
								DataPackage.SourceIndex[0] = IndicesArray[CollisionPoint.Indices[1]][0];
								DataPackage.SourceIndex[1] = IndicesArray[CollisionPoint.Indices[1]][1];
								DataPackage.SourceIndex[2] = IndicesArray[CollisionPoint.Indices[1]][2];
								DataPackage.SourceWeights[0] = CollisionPoint.Bary[1]; //convention: Bary[0] point, Bary[1:3] triangle
								DataPackage.SourceWeights[1] = CollisionPoint.Bary[2];
								DataPackage.SourceWeights[2] = CollisionPoint.Bary[3];
								if (TManagedArray<float>* Mass = InCollection.FindAttribute<float>("Mass", FGeometryCollection::VerticesGroup))
								{
									float MinMass = (*Mass)[DataPackage.TargetIndex[0]];
									float MaxMass = (*Mass)[DataPackage.TargetIndex[0]];
									DataPackage.Stiffness = 0.f;
									for (int32 k = 0; k < 3; k++)
									{
										MinMass = FGenericPlatformMath::Min(MinMass, (*Mass)[DataPackage.SourceIndex[k]]);
										MaxMass = FGenericPlatformMath::Max(MaxMass, (*Mass)[DataPackage.SourceIndex[k]]);
										DataPackage.Stiffness += DataPackage.SourceWeights[k] * PositionTargetStiffness * (*Mass)[DataPackage.SourceIndex[k]];
									}
#if WITH_EDITOR
									MassRatioArray.Add(MaxMass / MinMass);
#endif
									DataPackage.Stiffness += DataPackage.TargetWeights[0] * PositionTargetStiffness * (*Mass)[DataPackage.TargetIndex[0]];
								}
								else
								{
									DataPackage.Stiffness = PositionTargetStiffness;
								}
								PositionTargets.AddPositionTarget(DataPackage);
							}
						}
					}
#if WITH_EDITOR
					MassRatioArray.Sort();
					if (MassRatioArray.Num())
					{
						UE_LOG(LogChaosFlesh, Warning, TEXT("SetVertexTrianglePositionTargetBinding: Max mass ratio = %f, median mass ratio = %f")
							, MassRatioArray[MassRatioArray.Num()-1], MassRatioArray[MassRatioArray.Num()/2]);
					}
#endif
				}
			}
		}
		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}

void FDeleteVertexTrianglePositionTargetBindingDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		if (IsConnected(&VertexSelection1) && IsConnected(&VertexSelection2))
		{
			const FDataflowVertexSelection& InVertexSelection1 = GetValue(Context, &VertexSelection1);
			const FDataflowVertexSelection& InVertexSelection2 = GetValue(Context, &VertexSelection2);
			const int32 VertexCount = InCollection.NumElements(FGeometryCollection::VerticesGroup);
			if (InVertexSelection1.Num() != VertexCount)
			{
				Context.Error(FString::Printf(
					TEXT("VertexSelection1 size (%d) is not equal to the collection's vertex count (%d)"),
					InVertexSelection1.Num(), VertexCount),
					this, Out);
			}
			if (InVertexSelection2.Num() != VertexCount)
			{
				Context.Error(FString::Printf(
					TEXT("VertexSelection2 size (%d) is not equal to the collection's vertex count (%d)"),
					InVertexSelection2.Num(), VertexCount),
					this, Out);
			}
			GeometryCollection::Facades::FPositionTargetFacade PositionTargets(InCollection);
			const int32 NumRemoved = PositionTargets.RemovePositionTarget(
				[&InVertexSelection1](const int32 VertexIdx) { return InVertexSelection1.IsSelected(VertexIdx); },
				[&InVertexSelection2](const int32 VertexIdx) { return InVertexSelection2.IsSelected(VertexIdx); });
			Context.Info(FString::Printf(
				TEXT("DeleteVertexTrianglePositionTargetBinding: removed %d springs between two VertexSelections"), 
				NumRemoved), this, Out);
		}
		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}

void FSetCollidableVerticesDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		if (IsConnected(&VertexSelection))
		{
			GeometryCollection::Facades::FCollisionFacade CollisionFacade(InCollection);
			const FDataflowVertexSelection& InDataflowVertexSelection = GetValue(Context, &VertexSelection);
			CollisionFacade.SetCollisionEnabled(InDataflowVertexSelection.AsArray());
		}
		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}

void FCreateAirTetrahedralConstraintDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Geometry;
	if (Out->IsA(&Collection))
	{
		TUniquePtr<FFleshCollection> InFleshCollection(GetValue(Context, &Collection).NewCopy<FFleshCollection>());
		Chaos::FFleshCollectionFacade TetCollection(*InFleshCollection);
		TObjectPtr<UDynamicMesh> OutDynamicMesh = NewObject<UDynamicMesh>();
		if (const TManagedArray<FVector3f>* Vertices = InFleshCollection->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup))
		{
			if (const TManagedArray<FIntVector>* Indices = InFleshCollection->FindAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup))
			{
				TManagedArray<FIntVector4>& Tetrahedron = InFleshCollection->AddAttribute<FIntVector4>(FTetrahedralCollection::TetrahedronAttribute, FTetrahedralCollection::TetrahedralGroup);
				TArray<FVector3f> Vertex = Vertices->GetConstArray();
				TetCollection.ComponentSpaceVertices(Vertex);
				GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(*InFleshCollection);
				TArray<int32> ComponentIndex = MeshFacade.GetGeometryGroupIndexArray();
				TArray<Chaos::TVector<int32, 3>> IndicesArray;
				for (int32 i = 0; i < Indices->Num(); i++)
				{
					Chaos::TVector<int32, 3> CurrentIndices(0);
					for (int32 j = 0; j < 3; j++)
					{
						CurrentIndices[j] = (*Indices)[i][j];
					}
					if (CurrentIndices[0] != INDEX_NONE
						&& CurrentIndices[1] != INDEX_NONE
						&& CurrentIndices[2] != INDEX_NONE)
					{
						IndicesArray.Emplace(CurrentIndices);
					}
				}

				TArray<int32> IndicesMap;
				if (IsConnected(&VertexSelection))
				{
					FDataflowVertexSelection InDataflowVertexSelection = GetValue<FDataflowVertexSelection>(Context, &VertexSelection);
					IndicesMap = InDataflowVertexSelection.AsArray();
				}
				else
				{
					TArray<TArray<int32>> LocalIndex;
					TArray<TArray<int32>>* LocalIndexPtr = &LocalIndex;
					TArray<TArray<int>> GlobalIndex = Chaos::Utilities::ComputeIncidentElements(IndicesArray, LocalIndexPtr);
					int32 ActualParticleCount = 0;
					for (int32 l = 0; l < GlobalIndex.Num(); l++)
					{
						if (GlobalIndex[l].Num() > 0)
						{
							ActualParticleCount += 1;
						}
					}
					IndicesMap.SetNum(ActualParticleCount);
					int32 CurrentParticleIndex = 0;
					for (int32 i = 0; i < GlobalIndex.Num(); i++)
					{
						if (GlobalIndex[i].Num() > 0)
						{
							IndicesMap[CurrentParticleIndex] = (*Indices)[GlobalIndex[i][0]][LocalIndex[i][0]];
							CurrentParticleIndex += 1;
						}
					}
				}

				TArray<Chaos::TVec3<Chaos::FReal>> VertexTVec3;
				VertexTVec3.SetNum(Vertex.Num());
				for (int32 VertexIdx = 0; VertexIdx < Vertex.Num(); VertexIdx++)
				{
					VertexTVec3[VertexIdx] = Chaos::TVec3<Chaos::FReal>(Vertex[VertexIdx]);
				}
				Chaos::FTriangleMesh TriangleMesh;
				TriangleMesh.Init(IndicesArray);
				Chaos::FTriangleMesh::TSpatialHashType<Chaos::FReal> SpatialHash;
				TConstArrayView<Chaos::TVec3<Chaos::FReal>> ConstArrayViewVertex(VertexTVec3);
				TriangleMesh.BuildSpatialHash(ConstArrayViewVertex, SpatialHash, Chaos::FReal(SearchRadius));
				TArray<FIntVector4> NewTetrahedra;
				auto ComputeDihedralAngle = [](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
					{
						FVector3f Normal1 = FVector3f::CrossProduct(B - A, C - A).GetSafeNormal();
						FVector3f Normal2 = FVector3f::CrossProduct(B - A, D - A).GetSafeNormal();

						float CosTheta = FVector3f::DotProduct(Normal1, Normal2);
						return FMath::RadiansToDegrees(FMath::Acos(CosTheta));
					};
				auto IfTetInverted = [](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
					{
						return (D - A).Dot(FVector3f::CrossProduct(B - A, C - A)) < 0;
					};
				int32 NumSkippedDihedral = 0;
				for (int32 PointIndex : IndicesMap)
				{
					TArray<Chaos::TTriangleCollisionPoint<Chaos::FReal>> Result;
					if (TriangleMesh.PointClosestTriangleQuery(SpatialHash, ConstArrayViewVertex,
						PointIndex, VertexTVec3[PointIndex], Chaos::FReal(SearchRadius) / 2.f, Chaos::FReal(SearchRadius) / 2.f,
						[this, &ComponentIndex, &IndicesArray](const int32 PointIndex, const int32 TriangleIndex)->bool
						{
							return ComponentIndex[PointIndex] != ComponentIndex[IndicesArray[TriangleIndex][0]];
						},
						Result))
					{
						for (const Chaos::TTriangleCollisionPoint<Chaos::FReal>& CollisionPoint : Result)
						{
							int32 Tri0 = IndicesArray[CollisionPoint.Indices[1]][0];
							int32 Tri1 = IndicesArray[CollisionPoint.Indices[1]][1];
							int32 Tri2 = IndicesArray[CollisionPoint.Indices[1]][2];
							float DihedralAngle = ComputeDihedralAngle(Vertex[PointIndex], Vertex[Tri0], Vertex[Tri1], Vertex[Tri2]);
							if (DihedralAngle < 10 || DihedralAngle > 170)
							{
								NumSkippedDihedral++;
								continue;
							}
							if (IfTetInverted(Vertex[PointIndex], Vertex[Tri0], Vertex[Tri1], Vertex[Tri2]))
							{
								Swap(Tri0, Tri1);
							}
							NewTetrahedra.Add(FIntVector4(PointIndex,
								Tri0,
								Tri1,
								Tri2));
							break;					
						}
					}
				}
				int32 StartSize = InFleshCollection->AddElements(NewTetrahedra.Num(), FTetrahedralCollection::TetrahedralGroup);
				for (int32 Idx = 0; Idx < NewTetrahedra.Num(); ++Idx)
				{
					Tetrahedron[StartSize + Idx] = NewTetrahedra[Idx];
				}
				InFleshCollection->InitIncidentElements(); //recompute incident elements after appending new tet constraints
				UE_LOG(LogChaosFlesh, Warning, TEXT("CreateAirTetrahedralConstraint: Added %d volumetric constraints.")
					, NewTetrahedra.Num());
				UE_LOG(LogChaosFlesh, Warning, TEXT("CreateAirTetrahedralConstraint: Skipped %d volumetric constraints due to extreme dihedral angles.")
					, NumSkippedDihedral);
				//Draw dynamic mesh of new tet boundary
				auto FloatVert = [](FVector3d V) { return FVector3f(V.X, V.Y, V.Z); };
				auto DoubleVert = [](FVector3f V) { return FVector3d(V.X, V.Y, V.Z); };
				OutDynamicMesh->Reset();
				FDynamicMesh3& OutDynamicMesh3 = OutDynamicMesh->GetMeshRef();
				OutDynamicMesh3.EnableAttributes();

				// Compute boundary triangle mesh
				TArray<FIntVector3> SurfaceElements = UE::Dataflow::GetSurfaceTriangles(NewTetrahedra, /*bKeepInterior = */ false);
				for (int32 TriangleIndex = 0; TriangleIndex < SurfaceElements.Num(); ++TriangleIndex)
				{
					int v0 = OutDynamicMesh3.AppendVertex(DoubleVert(Vertex[SurfaceElements[TriangleIndex][0]]));
					int v1 = OutDynamicMesh3.AppendVertex(DoubleVert(Vertex[SurfaceElements[TriangleIndex][1]]));
					int v2 = OutDynamicMesh3.AppendVertex(DoubleVert(Vertex[SurfaceElements[TriangleIndex][2]]));
					OutDynamicMesh3.AppendTriangle(FIndex3i(v0, v1, v2));
				}
				
				// Compute normals
				OutDynamicMesh3.EnableVertexNormals(FVector3f(1, 0, 0));
				FMeshNormals MeshNormals(&OutDynamicMesh3);
				MeshNormals.ComputeVertexNormals();
				for (int32 VertexIndex = 0; VertexIndex < OutDynamicMesh3.VertexCount(); ++VertexIndex)
				{
					OutDynamicMesh3.SetVertexNormal(VertexIndex, FloatVert(MeshNormals[VertexIndex]));
				}
			} // if Indices
		} // if Vertices
		SetValue(Context, MoveTemp(static_cast<FManagedArrayCollection&>(*InFleshCollection.Release())), &Collection);
		SetValue(Context, OutDynamicMesh, &DynamicMesh);
	}
}