// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/ChaosFleshSetFleshBonePositionTargetBindingNode.h"

#include "Engine/SkeletalMesh.h"
#include "Chaos/BoundingVolumeHierarchy.h"
#include "Chaos/Utilities.h"
#include "GeometryCollection/Facades/CollectionKinematicBindingFacade.h"
#include "GeometryCollection/Facades/CollectionPositionTargetFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/Facades/CollectionTransformFacade.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshAttributes.h"
#include "ChaosFlesh/ChaosFlesh.h"

#include "BoneWeights.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosFleshSetFleshBonePositionTargetBindingNode)

//DEFINE_LOG_CATEGORY_STATIC(ChaosFleshSetFleshBonePositionTargetBindingNodeLog, Log, All);

void FSetFleshBonePositionTargetBindingDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<DataType>(&Collection))
	{
		DataType InCollection = GetValue<DataType>(Context, &Collection);
#if WITH_EDITORONLY_DATA
		if (TObjectPtr<USkeletalMesh> BoneSkeletalMesh = GetValue<TObjectPtr<USkeletalMesh>>(Context, &SkeletalMeshIn))
		{
			const TManagedArray<FIntVector>* Indices = InCollection.FindAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup);
			const TManagedArray<FVector3f>* Vertices = InCollection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
			const TManagedArray<FTransform3f>* Transform = InCollection.FindAttribute<FTransform3f>("Transform", FTransformCollection::TransformGroup);
			const TManagedArray<FString>* TransformBoneName = InCollection.FindAttribute<FString>("BoneName", FTransformCollection::TransformGroup);
			GeometryCollection::Facades::FCollectionTransformFacade TransformFacade(InCollection);
			const FReferenceSkeleton& ReferenceSkeleton = BoneSkeletalMesh->GetRefSkeleton();
			const int32 LODIndex = 0;
			if (Indices && Vertices && Transform && TransformBoneName)
			{
				FSkeletalMeshRenderData* RenderData = BoneSkeletalMesh->GetResourceForRendering();
				FMeshDescription MeshDescription;
				if (BoneSkeletalMesh->CloneMeshDescription(LODIndex, MeshDescription) && RenderData->LODRenderData.Num())
				{
					FSkeletalMeshLODRenderData* LODRenderData = &RenderData->LODRenderData[LODIndex];
					FSkeletalMeshAttributes MeshAttribs(MeshDescription);
					FSkinWeightsVertexAttributesRef VertexSkinWeights = MeshAttribs.GetVertexSkinWeights();
					int32 NumSkeletonVertices = MeshDescription.Vertices().Num();

					Chaos::FReal SphereRadius = (Chaos::FReal)0.;

					Chaos::FVec3f CoordMaxs(-FLT_MAX);
					Chaos::FVec3f CoordMins(FLT_MAX);
					for (int32 i = 0; i < NumSkeletonVertices; i++)
					{
						CoordMaxs = CoordMaxs.ComponentwiseMax(MeshDescription.GetVertexPosition(i));
						CoordMins = CoordMins.ComponentwiseMin(MeshDescription.GetVertexPosition(i));
					}
					Chaos::FVec3f CoordDiff = (CoordMaxs - CoordMins) * VertexRadiusRatio;
					SphereRadius = Chaos::FReal(FGenericPlatformMath::Max(CoordDiff[0], FGenericPlatformMath::Max(CoordDiff[1], CoordDiff[2])));

					TArray<Chaos::FSphere*> VertexSpherePtrs;
					TArray<Chaos::FSphere> VertexSpheres;

					VertexSpheres.Init(Chaos::FSphere(Chaos::TVec3<Chaos::FReal>(0), SphereRadius), NumSkeletonVertices);
					VertexSpherePtrs.SetNum(NumSkeletonVertices);

					for (int32 i = 0; i < int32(NumSkeletonVertices); i++)
					{
						Chaos::TVec3<Chaos::FReal> SphereCenter(MeshDescription.GetVertexPosition(i));
						Chaos::FSphere VertexSphere(SphereCenter, SphereRadius);
						VertexSpheres[i] = Chaos::FSphere(SphereCenter, SphereRadius);
						VertexSpherePtrs[i] = &VertexSpheres[i];
					}
					Chaos::TBoundingVolumeHierarchy<
						TArray<Chaos::FSphere*>,
						TArray<int32>,
						Chaos::FReal,
						3> VertexBVH(VertexSpherePtrs);

					GeometryCollection::Facades::FVertexBoneWeightsFacade VertexBoneWeightsFacade(InCollection);

					

					//Mapping from SKM bone index to Collection bone index
					const TMap<FString, int32> BoneNameIndexMap = TransformFacade.BoneNameIndexMap();
					TMap<int32, int32> SKMBoneIndexToCollectionBoneIndex;
					for (int32 BoneIndex = 0; BoneIndex < ReferenceSkeleton.GetNum(); ++BoneIndex)
					{
						FString SKMBoneName = ReferenceSkeleton.GetRefBoneInfo()[BoneIndex].Name.ToString();
						if (BoneNameIndexMap.Contains(SKMBoneName))
						{
							SKMBoneIndexToCollectionBoneIndex.Add(BoneIndex, BoneNameIndexMap[SKMBoneName]);
						}
					}

					if (SkeletalBindingMode == ESkeletalBindingMode::Dataflow_SkeletalBinding_Kinematic)
					{
						for (int32 i = 0; i < Vertices->Num(); ++i)
						{
							//only work on particles that are not kinematic:
							if (!VertexBoneWeightsFacade.IsKinematicVertex(i))
							{
								TArray<int32> ParticleIntersection = VertexBVH.FindAllIntersections((*Vertices)[i]);
								int32 MinIndex = -1;
								float MinDis = SphereRadius;
								for (int32 j = 0; j < ParticleIntersection.Num(); j++)
								{
									Chaos::FRealSingle CurrentDistance = ((*Vertices)[i] - MeshDescription.GetVertexPosition(ParticleIntersection[j])).Size();
									if (CurrentDistance < MinDis)
									{
										MinDis = CurrentDistance;
										MinIndex = ParticleIntersection[j];
									}
								}

								if (MinIndex != -1)
								{
									FVertexBoneWeights BoneWeights = VertexSkinWeights.Get(FVertexID(MinIndex));
									const int32 InfluenceCount = BoneWeights.Num();
									TArray<int32> VertexBoneIndex;
									TArray<float> VertexBoneWeight;
									for (int32 InfluenceIndex = 0; InfluenceIndex < InfluenceCount; ++InfluenceIndex)
									{
										if (SKMBoneIndexToCollectionBoneIndex.Contains(BoneWeights[InfluenceIndex].GetBoneIndex()))
										{
											VertexBoneIndex.Add(SKMBoneIndexToCollectionBoneIndex[BoneWeights[InfluenceIndex].GetBoneIndex()]);
											VertexBoneWeight.Add(BoneWeights[InfluenceIndex].GetWeight());
										}
									}
									VertexBoneWeightsFacade.ModifyBoneWeight(i, VertexBoneIndex, VertexBoneWeight);
									VertexBoneWeightsFacade.SetVertexKinematic(i);
								}
							}
						}
					}
					else
					{
						TMap<int32, int32> BoneVertexToCollectionMap;
						GeometryCollection::Facades::FPositionTargetFacade PositionTargets(InCollection);
						PositionTargets.DefineSchema();

						for (int32 i = 0; i < Vertices->Num(); ++i)
						{
							//only work on particles that are not kinematic:
							if (!VertexBoneWeightsFacade.IsKinematicVertex(i))
							{
								TArray<int32> ParticleIntersection = VertexBVH.FindAllIntersections((*Vertices)[i]);
								int32 MinIndex = -1;
								float MinDis = SphereRadius;
								for (int32 j = 0; j < ParticleIntersection.Num(); j++)
								{
									Chaos::FRealSingle CurrentDistance = ((*Vertices)[i] - MeshDescription.GetVertexPosition(ParticleIntersection[j])).Size();
									if (CurrentDistance < MinDis)
									{
										MinDis = CurrentDistance;
										MinIndex = ParticleIntersection[j];
									}
								}

								if (MinIndex != -1)
								{
									// add kinematic particles
									int32 ParticleIndex = InCollection.AddElements(1, FGeometryCollection::VerticesGroup);
									TManagedArray<FVector3f>& CurrentVertices = InCollection.ModifyAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);

									CurrentVertices[ParticleIndex] = MeshDescription.GetVertexPosition(MinIndex);

									FVertexBoneWeights BoneWeights = VertexSkinWeights.Get(FVertexID(MinIndex));
									const int32 InfluenceCount = BoneWeights.Num();
									TArray<int32> VertexBoneIndex;
									TArray<float> VertexBoneWeight;
									for (int32 InfluenceIndex = 0; InfluenceIndex < InfluenceCount; ++InfluenceIndex)
									{
										if (SKMBoneIndexToCollectionBoneIndex.Contains(BoneWeights[InfluenceIndex].GetBoneIndex()))
										{
											VertexBoneIndex.Add(SKMBoneIndexToCollectionBoneIndex[BoneWeights[InfluenceIndex].GetBoneIndex()]);
											VertexBoneWeight.Add(BoneWeights[InfluenceIndex].GetWeight());
										}
									}
									VertexBoneWeightsFacade.ModifyBoneWeight(ParticleIndex, VertexBoneIndex, VertexBoneWeight);
									VertexBoneWeightsFacade.SetVertexKinematic(ParticleIndex);

									GeometryCollection::Facades::FPositionTargetsData DataPackage;
									DataPackage.TargetIndex.Init(ParticleIndex, 1);
									DataPackage.TargetWeights.Init(1.f, 1);
									DataPackage.SourceWeights.Init(1.f, 1);
									DataPackage.SourceIndex.Init(i, 1);
									if (const TManagedArray<float>* Mass = InCollection.FindAttribute<float>("Mass", FGeometryCollection::VerticesGroup))
									{
										//Target is kinematic, only compute stiffness from source
										DataPackage.Stiffness = PositionTargetStiffness * (*Mass)[i];
									}
									else
									{
										DataPackage.Stiffness = PositionTargetStiffness;
									}
									PositionTargets.AddPositionTarget(DataPackage);
								}
							}
						}
					}
				}
			}
		}
#else
		ensureMsgf(false, TEXT("SetFleshBonePositionTargetBinding is an editor only node."));
#endif
		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}