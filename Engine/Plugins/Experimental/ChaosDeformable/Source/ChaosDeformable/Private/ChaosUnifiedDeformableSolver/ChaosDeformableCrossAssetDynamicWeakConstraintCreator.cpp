// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"
#include "Chaos/Plane.h"

namespace Chaos::Softs
{
	bool bUseOffsetGeometricContact = true;
	FAutoConsoleVariableRef CVarDeformableUseOffsetGeometricContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), bUseOffsetGeometricContact, TEXT("Enable/disable Offset Geometric Contact method for collision. [def: true]"));

	bool bUseOffsetGeometricContactEdgeEdge = false;
	FAutoConsoleVariableRef CVarDeformableUseOffsetGeometricContactEdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), bUseOffsetGeometricContactEdgeEdge, TEXT("Enable/disable edge-edge collison for Offset Geometric Contact method. [def: false]"));


	FCrossAssetDynamicSpringConstraintCreator::FCrossAssetDynamicSpringConstraintCreator()
		: Evolution(nullptr)
		, DeformableCrossAssetConstraints(MakeShared<FDeformableCrossAssetConstraints>())
	{}

	void FCrossAssetDynamicSpringConstraintCreator::Initialize(Softs::FDeformableEvolution* InEvolution,
		const TSharedRef<const FManagedArrayCollection>& InManagedArrayCollection,
		const TArray<const ::Chaos::FTriangleMesh*>& InTriangleMeshes,
		const TArray<int32>& NumParticles,
		TSharedRef<FDeformableCrossAssetConstraints> InDeformableCrossAssetConstraints)
	{
		Evolution = InEvolution;
		DeformableCrossAssetConstraints = InDeformableCrossAssetConstraints;
		const Softs::FCollectionPropertyConstFacade Property = Softs::FCollectionPropertyConstFacade(InManagedArrayCollection);
		if (GetUseAssetCollisions(Property, false))
		{
			SetTriangleMesh(InTriangleMeshes, NumParticles);
			SpringStiffnessMultiplier = GetAssetCollisionStiffness(Property, 0.f);
			DetectRadius = GetAssetCollisionSearchRadius(Property, 0.f);
			RepulsionRadius = GetAssetCollisionRepulsionRadius(Property, 0.f);
			if (bUseOffsetGeometricContact)
			{
				AddOffsetGeometricContactCollisionDetectionInitRule();
				// Runs after PostInitialGuessParallelInits (GSMain::Init wipes transient topology).
				Evolution->AddPostInitialGuessCrossAssetInit(
					[CrossAssetConstraints = DeformableCrossAssetConstraints](const TArray<Softs::FSolverParticlesRange>& /*SoftBodyParticles*/, const Softs::FSolverReal /*Dt*/)
					{
						CrossAssetConstraints->ReAddDynamicTransientConstraints();
					});
			}
		}
	}

	void FCrossAssetDynamicSpringConstraintCreator::SetTriangleMesh(const TArray<const ::Chaos::FTriangleMesh*>& InTriangleMeshes, const TArray<int32>& NumParticles)
	{
		check(InTriangleMeshes.Num() == NumParticles.Num());
		TriangleMeshes = InTriangleMeshes;
		TriangleMeshCollisions.Reset();
		TriangleMeshCollisions.Reserve(InTriangleMeshes.Num());
		for (int32 MeshIdx = 0; MeshIdx < InTriangleMeshes.Num(); ++MeshIdx)
		{
			TriangleMeshCollisions.Add(InTriangleMeshes[MeshIdx]
				? MakeUnique<Softs::FPBDTriangleMeshCollisions>(
					/*InOffset = */ 0,
					NumParticles[MeshIdx],
					*InTriangleMeshes[MeshIdx],
					/*bInGlobalIntersectionAnalysis = */ false,
					/*bInContourMinimization = */ false)
				: nullptr);
		}
	}

	bool FCrossAssetDynamicSpringConstraintCreator::IsCollidable(int32 SoftBodyId) const
	{
		return TriangleMeshes.IsValidIndex(SoftBodyId) && TriangleMeshes[SoftBodyId] && Evolution && Evolution->IsSoftBodyActive(SoftBodyId);
	}

	void FCrossAssetDynamicSpringConstraintCreator::AddOffsetGeometricContactCollisionDetectionInitRule()
	{
		Evolution->AddOffsetGeometricContactCollisionDetectionInit(
			[this](const TArray<Softs::FSolverParticlesRange>& SoftBodyParticles,
				const TArray<FSolverAABB3>& SoftBodyBounds,
				TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
				TArray<TArrayView<bool>>& IsParticleInContact,
				FSolverReal InParticleConservativeBoundRatio)
			{
				if (ValidateParticles(SoftBodyParticles))
				{
					InitializeBounds(ParticleConservativeBounds);
					DeformableCrossAssetConstraints->ClearDynamicConstraintRules();
					BroadPhaseAABBTest(SoftBodyBounds);
					if (!this->PointTriangleCollisionDetectionSpatialHashOffsetGeometricContact(SoftBodyParticles, ParticleConservativeBounds, InParticleConservativeBoundRatio))
					{
						return false;
					}
					if (bUseOffsetGeometricContactEdgeEdge)
					{
						this->EdgeEdgeCollisionDetectionSpatialHashOffsetGeometricContact(SoftBodyParticles, ParticleConservativeBounds, InParticleConservativeBoundRatio);
					}
					InitializeGSTransientColor();
					HandleParticleConservativeBounds(SoftBodyParticles, ParticleConservativeBounds, IsParticleInContact, InParticleConservativeBoundRatio);
					return true;
				}
				return false;
			});
	}

	bool FCrossAssetDynamicSpringConstraintCreator::ValidateParticles(const TArray<FSolverParticlesRange>& SoftBodyParticles)
	{
		for (int32 MeshIdx = 0; MeshIdx < SoftBodyParticles.Num(); ++MeshIdx)
		{
			//NaN check
			for (int32 ParticleIdx = 0; ParticleIdx < SoftBodyParticles[MeshIdx].Size(); ++ParticleIdx)
			{
				if (!FMath::IsFinite(SoftBodyParticles[MeshIdx].GetP(ParticleIdx).SizeSquared()))
				{
					return false;
				}
			}
		}
		return true;
	}

	void FCrossAssetDynamicSpringConstraintCreator::InitializeBounds(TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds)
	{
		for (int32 MeshIdx = 0; MeshIdx < ParticleConservativeBounds.Num(); ++MeshIdx)
		{
			for (int32 ParticleIdx = 0; ParticleIdx < ParticleConservativeBounds[MeshIdx].Num(); ++ParticleIdx)
			{
				ParticleConservativeBounds[MeshIdx][ParticleIdx] = TNumericLimits<FSolverReal>::Max();
			}
		}
	}

	void FCrossAssetDynamicSpringConstraintCreator::BroadPhaseAABBTest(const TArray<FSolverAABB3>& InSoftBodyBounds)
	{
		const FSolverReal HalfRadius = DetectRadius / 2;
		TArray<FSolverAABB3> SoftBodyBounds = InSoftBodyBounds;
		SoftBodyContactMap.Empty();
		SoftBodyContactMap.SetNum(SoftBodyBounds.Num());
		for (int32 SoftBodyIdx = 0; SoftBodyIdx < SoftBodyBounds.Num(); ++SoftBodyIdx)
		{
			SoftBodyBounds[SoftBodyIdx].Thicken(HalfRadius);
		}
		for (int32 SoftBodyIdx = 0; SoftBodyIdx < SoftBodyBounds.Num(); ++SoftBodyIdx)
		{
			if (!IsCollidable(SoftBodyIdx))
			{
				continue;
			}
			// TODO: add self collision within soft body
			for (int32 OtherSoftBodyIdx = SoftBodyIdx + 1; OtherSoftBodyIdx < SoftBodyBounds.Num(); ++OtherSoftBodyIdx)
			{
				if (IsCollidable(OtherSoftBodyIdx) && SoftBodyBounds[SoftBodyIdx].Intersects(SoftBodyBounds[OtherSoftBodyIdx]))
				{
					SoftBodyContactMap[SoftBodyIdx].Add(OtherSoftBodyIdx);
					SoftBodyContactMap[OtherSoftBodyIdx].Add(SoftBodyIdx);
				}
			}
		}
	}

	bool FCrossAssetDynamicSpringConstraintCreator::PointTriangleCollisionDetectionSpatialHashOffsetGeometricContact(
		const TArray<FSolverParticlesRange>& SoftBodyParticles, 
		TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
		FSolverReal ParticleConservativeBoundRatio)
	{
		check(SoftBodyParticles.Num() == TriangleMeshCollisions.Num());
		check(SoftBodyParticles.Num() == ParticleConservativeBounds.Num());
		check(SoftBodyParticles.Num() == SoftBodyContactMap.Num());
		// Update ParticleConservativeBounds if within DetectRadius
		// but only add repulsion constraint if within RepulsionRadius
		const FSolverReal HalfRadius = DetectRadius / 2;
		
		for (int32 MeshIdx = 0; MeshIdx < TriangleMeshCollisions.Num(); ++MeshIdx)
		{
			if (SoftBodyContactMap[MeshIdx].Num() == 0)
			{
				continue; // failed broad phase AABB collision, don't build SpatialHash
			}
			// prevent particle positions overflow
			constexpr FSolverReal Huge = (FSolverReal)UE_FLOAT_NON_FRACTIONAL;
			for (int32 ParticleIdx = 0; ParticleIdx < SoftBodyParticles[MeshIdx].Size(); ++ParticleIdx)
			{
				const FVector3f Pos = SoftBodyParticles[MeshIdx].GetX(ParticleIdx);
				if (FMath::Abs(Pos.X) > Huge || FMath::Abs(Pos.Y) > Huge || FMath::Abs(Pos.Z) > Huge)
				{
					return false;
				}
			}
			TriangleMeshCollisions[MeshIdx]->InitFlesh(SoftBodyParticles[MeshIdx], DetectRadius, /*bUseFullMesh*/ true);
		}

		for (int32 ParticleMeshIdx = 0; ParticleMeshIdx < SoftBodyContactMap.Num(); ++ParticleMeshIdx)
		{
			check(ParticleConservativeBounds[ParticleMeshIdx].Num() == SoftBodyParticles[ParticleMeshIdx].Size());
			for (int32 MeshIdx: SoftBodyContactMap[ParticleMeshIdx])
			{
				TArray<TArray<int32>> PositionTargetIndices;
				TArray<TArray<FSolverReal>> PositionTargetWeights;
				TArray<TArray<int32>> PositionTargetSecondIndices;
				TArray<TArray<FSolverReal>> PositionTargetSecondWeights;
				TArray<FSolverReal> PositionTargetStiffness;
				const FSolverParticlesRange& TriangleMeshParticle = SoftBodyParticles[MeshIdx];
				for (int32 ParticleIdx = 0; ParticleIdx < SoftBodyParticles[ParticleMeshIdx].Size(); ++ParticleIdx)
				{
					TArray<TTriangleCollisionPoint<FSolverReal>> Result;
					if (TriangleMeshes[MeshIdx]->PointClosestTriangleQuery<FSolverReal>(TriangleMeshCollisions[MeshIdx]->GetDynamicSpatialHash(),
						[&TriangleMeshParticle](int32 PointIndex)->const FSolverVec3&
						{
							return TriangleMeshParticle.GetP(PointIndex);
						},
						ParticleIdx, SoftBodyParticles[ParticleMeshIdx].GetP(ParticleIdx), HalfRadius, HalfRadius,
						[this](const int32 PointIndex, const int32 TriangleIndex)->bool
						{
							//TODO: add broad phase test
							return true;
						},
						Result))
					{
						for (const TTriangleCollisionPoint<FSolverReal>& CollisionPoint : Result)
						{
							const FSolverReal Distance = FMath::Abs(CollisionPoint.Phi);
							ParticleConservativeBounds[ParticleMeshIdx][ParticleIdx] = FMath::Min(ParticleConservativeBounds[ParticleMeshIdx][ParticleIdx], Distance);
							const TVector<int32, 3>& Elem = TriangleMeshes[MeshIdx]->GetElements()[CollisionPoint.Indices[1]];
							for (int32 TriVdx = 0; TriVdx < 3; ++TriVdx)
							{
								ParticleConservativeBounds[MeshIdx][Elem[TriVdx]] = FMath::Min(ParticleConservativeBounds[MeshIdx][Elem[TriVdx]], Distance);
							}
							if (Distance < RepulsionRadius)
							{
								PositionTargetIndices.Add({ Elem[0], Elem[1] ,Elem[2] });
								PositionTargetSecondIndices.Add({ ParticleIdx });
								PositionTargetWeights.Add({ CollisionPoint.Bary[1], CollisionPoint.Bary[2], CollisionPoint.Bary[3] });
								PositionTargetSecondWeights.Add({ FSolverReal(1.f) });
								FSolverReal SpringStiffness = 0.f;
								for (int32 k = 0; k < 3; k++)
								{
									SpringStiffness += CollisionPoint.Bary[k + 1] * SpringStiffnessMultiplier * SoftBodyParticles[MeshIdx].M(Elem[k]);
								}
								SpringStiffness += SpringStiffnessMultiplier * SoftBodyParticles[ParticleMeshIdx].M(ParticleIdx);
								PositionTargetStiffness.Add(SpringStiffness);
							}
						}
					}
				}
				if (PositionTargetIndices.Num())
				{
					DeformableCrossAssetConstraints->AddDynamicRepulsionConstraint(
						MeshIdx, ParticleMeshIdx,
						PositionTargetIndices,
						PositionTargetWeights,
						PositionTargetSecondIndices,
						PositionTargetSecondWeights,
						PositionTargetStiffness,
						RepulsionRadius);
				}
			}
		}
		return true;
	}

	void FCrossAssetDynamicSpringConstraintCreator::EdgeEdgeCollisionDetectionSpatialHashOffsetGeometricContact(
		const TArray<FSolverParticlesRange>& SoftBodyParticles,
		TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
		FSolverReal ParticleConservativeBoundRatio)
	{
		check(SoftBodyParticles.Num() == TriangleMeshes.Num());
		check(SoftBodyParticles.Num() == ParticleConservativeBounds.Num());
		check(SoftBodyParticles.Num() == SoftBodyContactMap.Num());
		auto IsFeasibleRegion = [](const TVec2<FSolverReal>& BaryX, const TVec2<FSolverReal>& BaryY)
			{
				// Contact point is in the middle but not on a vertex
				return UE_SMALL_NUMBER < BaryX[0] && UE_SMALL_NUMBER < BaryX[1] && UE_SMALL_NUMBER < BaryY[0] && UE_SMALL_NUMBER < BaryY[1];
			};
		// Use BVH for radius-varied edge spheres (Spatial hash only supports uniform radius)
		// TODO: change BVH to FDynamicAabbTree and use Overlap()
		// TODO: only update positions instead of rebuilding it every time
		TArray<TUniquePtr<FSphere>> VertexSphereUniquePtrs;
		TArray<TArray<FSphere*>> VertexSpherePtrs;
		TArray<TBoundingVolumeHierarchy<TArray<FSphere*>, TArray<int32>, FReal, 3>> EdgeBVHs;
		VertexSpherePtrs.SetNum(TriangleMeshes.Num());
		EdgeBVHs.SetNum(TriangleMeshes.Num());
		for (int32 MeshIdx = 0; MeshIdx < TriangleMeshes.Num(); ++MeshIdx)
		{
			if (SoftBodyContactMap[MeshIdx].Num() == 0)
			{
				continue; // failed broad phase AABB collision, don't build BVH
			}
			const FSegmentMesh& SegmentMesh = TriangleMeshes[MeshIdx]->GetSegmentMesh();
			const TArray<TVec2<int32>>& Elements = SegmentMesh.GetElements();
			VertexSpherePtrs[MeshIdx].Reserve(Elements.Num());
			for (int32 EdgeIdx = 0; EdgeIdx < Elements.Num(); ++EdgeIdx)
			{
				const int32 Vertex0 = Elements[EdgeIdx][0];
				const int32 Vertex1 = Elements[EdgeIdx][1];
				const TVec3<FSolverReal> EdgeCenter = (SoftBodyParticles[MeshIdx].P(Vertex0) + SoftBodyParticles[MeshIdx].P(Vertex1)) / 2;
				const FSolverReal EdgeLength = (SoftBodyParticles[MeshIdx].P(Vertex0) - SoftBodyParticles[MeshIdx].P(Vertex1)).Size();
				VertexSphereUniquePtrs.Add(MakeUnique<FSphere>(EdgeCenter, DetectRadius + EdgeLength / 2));
				VertexSpherePtrs[MeshIdx].Add(VertexSphereUniquePtrs.Last().Get());
			}
			EdgeBVHs[MeshIdx] = TBoundingVolumeHierarchy<TArray<FSphere*>, TArray<int32>, FReal, 3>(VertexSpherePtrs[MeshIdx]);
		}

		for (int32 BVHMeshIdx = 0; BVHMeshIdx < SoftBodyParticles.Num(); ++BVHMeshIdx)
		{
			if (SoftBodyContactMap[BVHMeshIdx].Num() == 0)
			{
				continue;
			}
			const TArray<TVec2<int32>>& BVHElements = TriangleMeshes[BVHMeshIdx]->GetSegmentMesh().GetElements();
			for (int32 EdgeCenterMeshIdx : SoftBodyContactMap[BVHMeshIdx])
			{
				if (EdgeCenterMeshIdx <= BVHMeshIdx)
				{
					// Edge-edge collision only checks each pair once
					// TODO: add self collision within soft body
					continue;
				}
				const TArray<TVec2<int32>>& EdgeCenterMeshElements = TriangleMeshes[EdgeCenterMeshIdx]->GetSegmentMesh().GetElements();
				TArray<TArray<int32>> PositionTargetIndices;
				TArray<TArray<FSolverReal>> PositionTargetWeights;
				TArray<TArray<int32>> PositionTargetSecondIndices;
				TArray<TArray<FSolverReal>> PositionTargetSecondWeights;
				TArray<FSolverReal> PositionTargetStiffness;
				for (int32 EdgeIdx = 0; EdgeIdx < VertexSpherePtrs[EdgeCenterMeshIdx].Num(); ++EdgeIdx)
				{
					FSolverReal MinDistance = TNumericLimits<FSolverReal>::Max();
					TVec2<FSolverReal> MinDBaryX(0);
					TVec2<FSolverReal> MinDBaryY(0);
					int32 MinDX0Idx = 0;
					int32 MinDX1Idx = 0;
					const int32 Y0Idx = EdgeCenterMeshElements[EdgeIdx][0];
					const int32 Y1Idx = EdgeCenterMeshElements[EdgeIdx][1];
					for (int32 CollisionEdgeIdx : EdgeBVHs[BVHMeshIdx].FindAllIntersections(VertexSpherePtrs[EdgeCenterMeshIdx][EdgeIdx]->GetCenterf()))
					{
						const int32 X0Idx = BVHElements[CollisionEdgeIdx][0];
						const int32 X1Idx = BVHElements[CollisionEdgeIdx][1];
						const TVec3<FSolverReal> X0 = SoftBodyParticles[BVHMeshIdx].P(X0Idx);
						const TVec3<FSolverReal> X1 = SoftBodyParticles[BVHMeshIdx].P(X1Idx);
						const TVec3<FSolverReal> Y0 = SoftBodyParticles[EdgeCenterMeshIdx].P(Y0Idx);
						const TVec3<FSolverReal> Y1 = SoftBodyParticles[EdgeCenterMeshIdx].P(Y1Idx);
						TVec2<FSolverReal> BaryX, BaryY;
						const FSolverReal Distance = Chaos::FindClosestPointAndBaryBetweenEdges(X0, X1, Y0, Y1, BaryX, BaryY);
						ParticleConservativeBounds[BVHMeshIdx][X0Idx] = FMath::Min(ParticleConservativeBounds[BVHMeshIdx][X0Idx], Distance);
						ParticleConservativeBounds[BVHMeshIdx][X1Idx] = FMath::Min(ParticleConservativeBounds[BVHMeshIdx][X1Idx], Distance);
						ParticleConservativeBounds[EdgeCenterMeshIdx][Y0Idx] = FMath::Min(ParticleConservativeBounds[EdgeCenterMeshIdx][Y0Idx], Distance);
						ParticleConservativeBounds[EdgeCenterMeshIdx][Y1Idx] = FMath::Min(ParticleConservativeBounds[EdgeCenterMeshIdx][Y1Idx], Distance);
						if (Distance < RepulsionRadius && IsFeasibleRegion(BaryX, BaryY))
						{
							MinDistance = Distance;
							MinDBaryX = BaryX;
							MinDBaryY = BaryY;
							MinDX0Idx = X0Idx;
							MinDX1Idx = X1Idx;
						}
					}
					if (MinDistance < DetectRadius)
					{
						PositionTargetIndices.Add({ MinDX0Idx, MinDX1Idx });
						PositionTargetSecondIndices.Add({ Y0Idx, Y1Idx });
						PositionTargetWeights.Add({ MinDBaryX[0], MinDBaryX[1] });
						PositionTargetSecondWeights.Add({ MinDBaryY[0], MinDBaryY[1] });
						const FSolverReal WeightedMass =
							MinDBaryX[0] * SoftBodyParticles[BVHMeshIdx].M(MinDX0Idx) +
							MinDBaryX[1] * SoftBodyParticles[BVHMeshIdx].M(MinDX1Idx) +
							MinDBaryY[0] * SoftBodyParticles[EdgeCenterMeshIdx].M(Y0Idx) +
							MinDBaryY[1] * SoftBodyParticles[EdgeCenterMeshIdx].M(Y1Idx);
						PositionTargetStiffness.Add(SpringStiffnessMultiplier * WeightedMass);
					}
				}
				if (PositionTargetIndices.Num())
				{
					DeformableCrossAssetConstraints->AddDynamicRepulsionConstraint(
						BVHMeshIdx, EdgeCenterMeshIdx,
						PositionTargetIndices,
						PositionTargetWeights,
						PositionTargetSecondIndices,
						PositionTargetSecondWeights,
						PositionTargetStiffness,
						RepulsionRadius);
				}
			}
		}
	}

	void FCrossAssetDynamicSpringConstraintCreator::InitializeGSTransientColor()
	{
		DeformableCrossAssetConstraints->InitializeGSTransientColor();
	}

	void FCrossAssetDynamicSpringConstraintCreator::HandleParticleConservativeBounds(
		const TArray<FSolverParticlesRange>& SoftBodyParticles,
		TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
		TArray<TArrayView<bool>>& IsParticleInContact,
		FSolverReal ParticleConservativeBoundRatio)
	{
		for (int32 ParticleMeshIdx = 0; ParticleMeshIdx < SoftBodyParticles.Num(); ++ParticleMeshIdx)
		{
			for (int32 ParticleIdx = 0; ParticleIdx < SoftBodyParticles[ParticleMeshIdx].Size(); ++ParticleIdx)
			{
				if (ParticleConservativeBounds[ParticleMeshIdx][ParticleIdx] < DetectRadius)
				{
					IsParticleInContact[ParticleMeshIdx][ParticleIdx] = true;
					ParticleConservativeBounds[ParticleMeshIdx][ParticleIdx] *= ParticleConservativeBoundRatio;
				}
			}
		}
	}
}// End namespace Chaos::Softs
