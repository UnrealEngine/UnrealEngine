// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVObjectAvoidance.h"

#include "MeshDescriptionAdapter.h"

#include "Data/PCGDynamicMeshData.h"

#include "DataTypes/PVGrowthData.h"

#include "DynamicMesh/DynamicMeshAABBTree3.h"

#include "Engine/StaticMesh.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVBudVectorsFacade.h"
#include "Facades/PVPointFacade.h"

#include "Helpers/PVUtilities.h"

FPCGDataTypeIdentifier UPVObjectAvoidanceSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGDataTypeIdentifier UPVObjectAvoidanceSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGElementPtr UPVObjectAvoidanceSettings::CreateElement() const
{
	return MakeShared<FPVObjectAvoidanceElement>();
}

bool FPVObjectAvoidanceElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVColliderImporterElement::ExecuteInternal);

	const static auto GetTriangleNormal = [](
		FMeshDescriptionTriangleMeshAdapter& Mesh,
		const int32 TID,
		TOptional<FVector> BaryCoords = TOptional<FVector>()
	)
		{
			if (Mesh.HasNormals() && BaryCoords.IsSet())
			{
				FVector3f NormalA, NormalB, NormalC;
				Mesh.GetTriNormals(TID, NormalA, NormalB, NormalC);
				return FVector(BaryCoords->X * NormalA + BaryCoords->Y * NormalB + BaryCoords->Z * NormalC).GetUnsafeNormal();
			}
			else
			{
				FVector VertexA, VertexB, VertexC;
				Mesh.GetTriVertices(TID, VertexA, VertexB, VertexC);
				return UE::Geometry::VectorUtil::Normal(VertexA, VertexB, VertexC);
			}
		};

	check(InContext);

	const UPVObjectAvoidanceSettings* InputSettings = InContext->GetInputSettings<UPVObjectAvoidanceSettings>();
	check(InputSettings);

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (!Inputs.IsEmpty())
	{
		if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Inputs[0].Data))
		{
			FManagedArrayCollection SkeletonCollection = InputData->GetCollection();
			UPVData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);

#if WITH_EDITORONLY_DATA
			PVE_LOOP_DEBUG_INIT(InputSettings, LoopDebugStepper, OutManagedArrayCollectionData);
#endif

			for (const auto& [MeshPath, Transform] : InputSettings->ObjectAvoidanceSettings.Colliders)
			{
				const UStaticMesh* ColliderMesh = MeshPath.LoadSynchronous();
				if (!ColliderMesh)
				{
					continue;
				}

#if WITH_EDITORONLY_DATA
				const FMeshDescription* MeshDescription = ColliderMesh->GetMeshDescription(0);
				FMeshDescriptionTriangleMeshAdapter Mesh(MeshDescription);
				UE::Geometry::TMeshAABBTree3 Octree(&Mesh);

				PV::Facades::FPointFacade PointFacade(SkeletonCollection);
				PV::Facades::FBranchFacade BranchFacade(SkeletonCollection);
				PV::Facades::FFoliageFacade FoliageFacade(SkeletonCollection);
				PV::Facades::FBudVectorsFacade BudVectorFacade = PV::Facades::FBudVectorsFacade(SkeletonCollection);

				TManagedArray<FVector3f>& PointPositions = PointFacade.ModifyPositions();
				TManagedArray<TArray<FVector3f>>& BudDirections = BudVectorFacade.ModifyBudDirections();
				TManagedArray<FVector3f>& FoliagePositions = FoliageFacade.ModifyPivotPositions();

				const auto ApplyOffsetToBranchSuccessors = [&](const int32 BranchIndex, const FVector3f& Offset)
					{
						for (const int32 BranchPoint : BranchFacade.GetPoints(BranchIndex))
						{
							PointPositions[BranchPoint] += Offset;
						}
						for (const int32 FoliageEntryId : FoliageFacade.GetFoliageEntryIdsForBranch(BranchIndex))
						{
							FoliagePositions[FoliageEntryId] += Offset;
						}

						const TArray<int32> BranchChildren = BranchFacade.GetChildren(BranchIndex);
						for (int32 BranchChild : BranchChildren)
						{
							const int32 ChildIndex = BranchFacade.GetBranchNumbers().Find(BranchChild);
							if (ChildIndex != INDEX_NONE)
							{
								for (const int32 ChildBranchPoint : BranchFacade.GetPoints(ChildIndex))
								{
									PointPositions[ChildBranchPoint] += Offset;
								}
								for (const int32 ChildFoliageEntryId : FoliageFacade.GetFoliageEntryIdsForBranch(ChildIndex))
								{
									FoliagePositions[ChildFoliageEntryId] += Offset;
								}
							}
						}
					};


				TArray<int32> BranchIndices;
				BranchIndices.Reserve(BranchFacade.GetElementCount());
				BranchFacade.GetSortedBranchIndicesByHierarchy(BranchIndices);

				for (int32 BranchIndex : BranchIndices)
				{
					PVE_LOOP_DEBUG_CHECK(break);
					
					const TArray<int32> BranchPoints = BranchFacade.GetPoints(BranchIndex);
					for (int32 BranchPointIndex = 1; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
					{
						const int32 PointIndex = BranchPoints[BranchPointIndex - 1];
						const int32 NextPointIndex = BranchPoints[BranchPointIndex];

						const FVector PointPosition = static_cast<FVector>(PointPositions[PointIndex]);
						const FVector NextPointPosition = static_cast<FVector>(PointPositions[NextPointIndex]);
						const FVector SegmentVector = NextPointPosition - PointPosition;

						const FTransform InverseTransform = Transform.Inverse();

						FRay3d Ray(PointPosition, SegmentVector);
						FRay3d InverseRay(InverseTransform.TransformPosition(Ray.Origin), InverseTransform.TransformVectorNoScale(Ray.Direction));

						const float PointLFR = PointFacade.GetLengthFromRoot(PointIndex);
						const float NextPointLFR = PointFacade.GetLengthFromRoot(NextPointIndex);

						const float PointScale = PointFacade.GetPointScale(PointIndex);
						const FVector MaxLengthVector = Ray.Direction * (SegmentVector.Length() + PointScale);
						const double MaxLength = InverseTransform.TransformVector(MaxLengthVector).Length();

						int32 HitTriangle = INDEX_NONE;
						FVector BaryCoords;
						if (double RayT; Octree.FindNearestHitTriangle(InverseRay, RayT, HitTriangle, BaryCoords, {MaxLength}))
						{
							const FVector HitNormal = Transform.TransformVectorNoScale(GetTriangleNormal(Mesh, HitTriangle, BaryCoords));

							if (FVector::DotProduct(Ray.Direction, HitNormal) > 0)
							{
								continue;
							}

							const FVector HitPoint = Transform.TransformPosition(InverseRay.PointAt(RayT));

							const FVector InvertedNormal = -HitNormal;
							const double DistanceToHit = FVector::Distance(PointPosition, HitPoint);
							const FVector BiNormal = FVector::CrossProduct(Ray.Direction, InvertedNormal);
							const FVector Tangent = FVector::CrossProduct(InvertedNormal, BiNormal);
							const FVector AvoidanceOffset = Tangent * DistanceToHit * (FVector::DotProduct(Ray.Direction, InvertedNormal) + 1);
							const FVector AvoidancePosition = HitPoint + AvoidanceOffset + HitNormal * PointScale;
							const FVector AvoidanceDirection = (AvoidancePosition - PointPosition).GetUnsafeNormal();

							const FVector OffsetPosition = PointPosition + AvoidanceDirection * FVector::Distance(PointPosition, NextPointPosition);
							const FVector3f Offset = FVector3f(OffsetPosition - NextPointPosition);

							PVE_LOOP_DEBUG_PARAMS_START()
								PVE_LOOP_DEBUG_DIRECTION_PARAM("Ray", Ray.Origin, MaxLengthVector);
								PVE_LOOP_DEBUG_DIRECTION_PARAM("Hit Normal", HitPoint, HitNormal);
								PVE_LOOP_DEBUG_POINT_PARAM("Hit Point", HitPoint);
								PVE_LOOP_DEBUG_DIRECTION_PARAM("Avoidance Direction", HitPoint, AvoidanceDirection);
								PVE_LOOP_DEBUG_VECTOR_PARAM("Offset Vector", NextPointPosition, OffsetPosition);
								PVE_LOOP_DEBUG_TEXT_PARAM("Hit Distance", (PointPosition + HitPoint) / 2.0f, FText::FromString(FString::Printf(TEXT("%.2f units"), DistanceToHit)));
							PVE_LOOP_DEBUG_PARAMS_END()

							PVE_LOOP_DEBUG_STEP(break);

							const int32 StartIndex = FMath::Max(1, BranchPointIndex - InputSettings->ObjectAvoidanceSettings.Smoothness);
							FVector3f PreviousSiblingPosition;
							for (int32 SiblingPointIndex = StartIndex; SiblingPointIndex < BranchPointIndex; ++SiblingPointIndex)
							{
								const int32 SiblingPoint = BranchPoints[SiblingPointIndex];
								const int32 NextSiblingPoint = BranchPoints[SiblingPointIndex + 1];

								const float SiblingPointLFR = PointFacade.GetLengthFromRoot(SiblingPoint);
								const float NextSiblingPointLFR = PointFacade.GetLengthFromRoot(NextSiblingPoint);

								const FVector3f PointOffset = Offset / FMath::Pow(1.1f, BranchPointIndex - SiblingPointIndex);

								if (SiblingPointIndex != StartIndex)
								{
									const FVector3f SiblingSegmentVector = PointPositions[SiblingPoint] - PreviousSiblingPosition;
									const FQuat4f Rotation = FQuat4f::FindBetween(SiblingSegmentVector, SiblingSegmentVector + PointOffset);
									for (const int32 FoliageEntryId : FoliageFacade.GetFoliageEntryIdsForBranch(BranchIndex))
									{
										const float FoliageLFR = FoliageFacade.GetLengthFromRoot(FoliageEntryId);
										if (FoliageLFR > SiblingPointLFR && FoliageLFR < NextSiblingPointLFR)
										{
											FoliagePositions[FoliageEntryId] += PointOffset;
											FoliageFacade.SetUpVector(
												FoliageEntryId,
												Rotation.RotateVector(FoliageFacade.GetUpVector(FoliageEntryId))
											);
											FoliageFacade.SetNormalVector(
												FoliageEntryId,
												Rotation.RotateVector(FoliageFacade.GetNormalVector(FoliageEntryId))
											);
										}
									}
									for (FVector3f& BudDirection : BudDirections[SiblingPoint])
									{
										BudDirection = Rotation.RotateVector(BudDirection);
									}
								}

								PreviousSiblingPosition = PointPositions[SiblingPoint];
								PointPositions[SiblingPoint] += PointOffset;

								const TArray<int32> BranchChildren = BranchFacade.GetImmediateChildren(BranchIndex);
								for (int32 ChildBranch : BranchChildren)
								{
									const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(ChildBranch);
									if (ChildBranchIndex != INDEX_NONE)
									{
										const int32 RootPoint = BranchFacade.GetRootPoint(ChildBranchIndex);
										const float ChildRootPointLFR = PointFacade.GetLengthFromRoot(RootPoint);
										if (ChildRootPointLFR >= SiblingPointLFR && ChildRootPointLFR < NextSiblingPointLFR)
										{
											ApplyOffsetToBranchSuccessors(ChildBranchIndex, PointOffset);
										}
									}
								}
							}


							for (int32 SiblingPointIndex = BranchPointIndex; SiblingPointIndex < BranchPoints.Num(); ++SiblingPointIndex)
							{
								PointPositions[BranchPoints[SiblingPointIndex]] += Offset;
							}

							const FQuat4f Rotation = FQuat4f::FindBetween(FVector3f(SegmentVector), FVector3f(SegmentVector) + Offset);
							for (const int32 FoliageEntryId : FoliageFacade.GetFoliageEntryIdsForBranch(BranchIndex))
							{
								const float FoliageLFR = FoliageFacade.GetLengthFromRoot(FoliageEntryId);
								if (FoliageLFR > PointLFR)
								{
									FoliagePositions[FoliageEntryId] += Offset;
									if (FoliageLFR < NextPointLFR)
									{
										FoliageFacade.SetUpVector(
											FoliageEntryId,
											Rotation.RotateVector(FoliageFacade.GetUpVector(FoliageEntryId))
										);
										FoliageFacade.SetNormalVector(
											FoliageEntryId,
											Rotation.RotateVector(FoliageFacade.GetNormalVector(FoliageEntryId))
										);
									}
								}
							}
							for (FVector3f& BudDirection : BudDirections[NextPointIndex])
							{
								BudDirection = Rotation.RotateVector(BudDirection);
							}

							const TArray<int32> BranchChildren = BranchFacade.GetImmediateChildren(BranchIndex);
							for (int32 ChildBranch : BranchChildren)
							{
								const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(ChildBranch);
								if (ChildBranchIndex != INDEX_NONE)
								{
									const int32 RootPoint = BranchFacade.GetRootPoint(ChildBranchIndex);
									if (PointFacade.GetLengthFromRoot(RootPoint) > PointLFR)
									{
										ApplyOffsetToBranchSuccessors(ChildBranchIndex, Offset);
									}
								}
							}
						}
					}
				}
#endif
			}

			OutManagedArrayCollectionData->Initialize(MoveTemp(SkeletonCollection));
			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);

			PVE_LOOP_DEBUG_END();
		}
	}

	return true;
}
