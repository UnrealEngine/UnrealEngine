// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationBake.h"

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "Containers/Map.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/Facades/CollectionTetrahedralBindingsFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/TransformCollection.h"
#include "Math/IntVector.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"

namespace Chaos
{
	namespace InverseMuscleActivationBakePrivate
	{
		struct FBoneInfluence
		{
			int32 BoneIndex = INDEX_NONE;
			float Weight = 0.f;
		};

		static bool BakeStreamlinePointSkinning(FManagedArrayCollection& Collection, const FInverseMuscleActivationBakeSettings& Settings, FInverseMuscleActivationBakeResult& OutResult)
		{
			using FMuscleActivationFacade = GeometryCollection::Facades::FMuscleActivationFacade;
			const FManagedArrayCollection& ConstCollection = Collection;
			const int32 NumPoints = ConstCollection.NumElements(FMuscleActivationFacade::StreamlinePointGroupName);
			const int32 NumBones = ConstCollection.NumElements(FTransformCollection::TransformGroup);
			const int32 NumVertices = ConstCollection.NumElements(FGeometryCollection::VerticesGroup);
			OutResult.NumStreamlinePoints = NumPoints;
			if (NumPoints == 0)
			{
				OutResult.Warnings.Add(TEXT("No muscle streamline points found; run ComputeFiberStreamline before baking."));
				return false;
			}

			const GeometryCollection::Facades::FVertexBoneWeightsFacade VertexBoneWeights(ConstCollection);
			if (!VertexBoneWeights.HasValidBoneIndicesAndWeights())
			{
				OutResult.Warnings.Add(TEXT("The collection has no vertex bone weights; streamline point skinning was not baked."));
				return false;
			}

			// ReadBindingsGroup asserts that the bindings schema exists, so check it first.
			using FTetrahedralBindings = GeometryCollection::Facades::FTetrahedralBindings;
			const bool bHasBindingsSchema = ConstCollection.HasAttribute(FTetrahedralBindings::MeshIdAttributeName, FTetrahedralBindings::MeshBindingsGroupName);
			FTetrahedralBindings StreamlineBindings(ConstCollection);
			if (!bHasBindingsSchema
				|| !StreamlineBindings.ReadBindingsGroup(/*TetMeshIdx = */ 0, FMuscleActivationFacade::StreamlineBindingsMeshId, /*LOD = */ 0)
				|| !StreamlineBindings.GetParentsRO() || !StreamlineBindings.GetWeightsRO())
			{
				OutResult.Warnings.Add(FString::Printf(TEXT("No \"%s\" tetrahedral bindings found; streamline point skinning was not baked."), *FMuscleActivationFacade::StreamlineBindingsMeshId.ToString()));
				return false;
			}
			const TManagedArray<FIntVector4>& Parents = StreamlineBindings.GetParentsRO()->Get();
			const TManagedArray<FVector4f>& BarycentricWeights = StreamlineBindings.GetWeightsRO()->Get();
			if (Parents.Num() != NumPoints || BarycentricWeights.Num() != NumPoints)
			{
				OutResult.Warnings.Add(FString::Printf(TEXT("The \"%s\" bindings have %d entries for %d streamline points; streamline point skinning was not baked."),
					*FMuscleActivationFacade::StreamlineBindingsMeshId.ToString(), Parents.Num(), NumPoints));
				return false;
			}

			const TManagedArray<TArray<int32>>& VertexBoneIndices = VertexBoneWeights.GetBoneIndices();
			const TManagedArray<TArray<float>>& VertexBoneWeightValues = VertexBoneWeights.GetBoneWeights();
			const int32 MaxInfluences = FMath::Max(Settings.MaxBoneInfluences, 1);

			FInverseMuscleActivationBakeSchema::DefineSchema(Collection);
			TManagedArray<TArray<int32>>& PointBoneIndices = Collection.ModifyAttribute<TArray<int32>>(FInverseMuscleActivationBakeSchema::PointBoneIndicesAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
			TManagedArray<TArray<float>>& PointBoneWeights = Collection.ModifyAttribute<TArray<float>>(FInverseMuscleActivationBakeSchema::PointBoneWeightsAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);

			TArray<FBoneInfluence, TInlineAllocator<32>> Influences;
			for (int32 PointIdx = 0; PointIdx < NumPoints; ++PointIdx)
			{
				Influences.Reset();
				for (int32 Corner = 0; Corner < 4; ++Corner)
				{
					const int32 VertexIdx = Parents[PointIdx][Corner];
					// Orphan reparenting can leave slightly negative barycentric weights for points outside the mesh; they carry no bone influence.
					const float Barycentric = FMath::Max(BarycentricWeights[PointIdx][Corner], 0.f);
					if (Barycentric <= 0.f || VertexIdx < 0 || VertexIdx >= NumVertices || !VertexBoneIndices.IsValidIndex(VertexIdx))
					{
						continue;
					}
					const TArray<int32>& BoneIndices = VertexBoneIndices[VertexIdx];
					const TArray<float>& BoneWeights = VertexBoneWeightValues[VertexIdx];
					for (int32 LocalIdx = 0; LocalIdx < BoneIndices.Num(); ++LocalIdx)
					{
						const int32 BoneIdx = BoneIndices[LocalIdx];
						const float Weight = Barycentric * (BoneWeights.IsValidIndex(LocalIdx) ? BoneWeights[LocalIdx] : 0.f);
						if (Weight <= 0.f || BoneIdx < 0 || BoneIdx >= NumBones)
						{
							continue;
						}
						FBoneInfluence* const Existing = Influences.FindByPredicate([BoneIdx](const FBoneInfluence& Influence) { return Influence.BoneIndex == BoneIdx; });
						if (Existing)
						{
							Existing->Weight += Weight;
						}
						else
						{
							Influences.Add({ BoneIdx, Weight });
						}
					}
				}

				// Strongest first; ties broken by bone index so the bake is deterministic.
				Influences.Sort([](const FBoneInfluence& A, const FBoneInfluence& B)
					{
						return A.Weight > B.Weight || (A.Weight == B.Weight && A.BoneIndex < B.BoneIndex);
					});
				if (Influences.Num() > MaxInfluences)
				{
					Influences.SetNum(MaxInfluences);
				}
				float TotalWeight = 0.f;
				for (const FBoneInfluence& Influence : Influences)
				{
					TotalWeight += Influence.Weight;
				}

				TArray<int32>& OutBoneIndices = PointBoneIndices[PointIdx];
				TArray<float>& OutBoneWeights = PointBoneWeights[PointIdx];
				OutBoneIndices.Reset(Influences.Num());
				OutBoneWeights.Reset(Influences.Num());
				if (TotalWeight > UE_SMALL_NUMBER)
				{
					for (const FBoneInfluence& Influence : Influences)
					{
						OutBoneIndices.Add(Influence.BoneIndex);
						OutBoneWeights.Add(Influence.Weight / TotalWeight);
					}
				}
				else
				{
					++OutResult.NumUnskinnedStreamlinePoints;
				}
			}
			if (OutResult.NumUnskinnedStreamlinePoints > 0)
			{
				OutResult.Warnings.Add(FString::Printf(TEXT("%d of %d streamline points have no bone influence through their tetrahedral bindings; they will not follow the pose. Weights on interior vertices are added by ComputeInteriorBoneWeights."),
					OutResult.NumUnskinnedStreamlinePoints, NumPoints));
			}
			return true;
		}

		static bool BakeBoneMass(FManagedArrayCollection& Collection, FInverseMuscleActivationBakeResult& OutResult)
		{
			const FManagedArrayCollection& ConstCollection = Collection;
			const int32 NumBones = ConstCollection.NumElements(FTransformCollection::TransformGroup);
			const TManagedArray<FVector3f>* RestVertex = ConstCollection.FindAttributeTyped<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
			const TManagedArray<float>* VertexMass = ConstCollection.FindAttributeTyped<float>("Mass", FGeometryCollection::VerticesGroup);
			if (NumBones == 0 || !RestVertex || !VertexMass)
			{
				OutResult.Warnings.Add(TEXT("The collection needs bones and the Vertices \"Vertex\" and \"Mass\" attributes; bone masses were not baked."));
				return false;
			}
			const GeometryCollection::Facades::FVertexBoneWeightsFacade VertexBoneWeights(ConstCollection);
			if (!VertexBoneWeights.HasValidBoneIndicesAndWeights())
			{
				OutResult.Warnings.Add(TEXT("The collection has no vertex bone weights; bone masses were not baked."));
				return false;
			}
			const TManagedArray<TArray<int32>>& VertexBoneIndices = VertexBoneWeights.GetBoneIndices();
			const TManagedArray<TArray<float>>& VertexBoneWeightValues = VertexBoneWeights.GetBoneWeights();

			// Accumulate in double: a flesh mesh has many small vertex masses.
			TArray<double> BoneMassSum;
			TArray<FVector3d> BoneMomentSum;
			BoneMassSum.Init(0.0, NumBones);
			BoneMomentSum.Init(FVector3d::ZeroVector, NumBones);
			for (int32 VertexIdx = 0; VertexIdx < RestVertex->Num(); ++VertexIdx)
			{
				// FDeformableSimulationFlesh: M = IsKinematicVertex ? 0 : Mass, and InvM = 0 when M is nearly zero (no gravity contribution).
				const float Mass = VertexMass->IsValidIndex(VertexIdx) ? (*VertexMass)[VertexIdx] : 0.f;
				if (VertexBoneWeights.IsKinematicVertex(VertexIdx) || FMath::IsNearlyZero(Mass))
				{
					continue;
				}
				const int32 DominantBone = VertexBoneIndices.IsValidIndex(VertexIdx) ? FInverseMuscleActivationRig::FindDominantBone(VertexBoneIndices[VertexIdx], VertexBoneWeightValues[VertexIdx]) : INDEX_NONE;
				if (DominantBone < 0 || DominantBone >= NumBones)
				{
					OutResult.UnassignedDynamicMass += double(Mass);
					continue;
				}
				BoneMassSum[DominantBone] += double(Mass);
				BoneMomentSum[DominantBone] += double(Mass) * FVector3d((*RestVertex)[VertexIdx]);
			}

			FInverseMuscleActivationBakeSchema::DefineSchema(Collection);
			TManagedArray<float>& BoneMass = Collection.ModifyAttribute<float>(FInverseMuscleActivationBakeSchema::BoneMassAttributeName, FTransformCollection::TransformGroup);
			TManagedArray<FVector3f>& BoneRestCOM = Collection.ModifyAttribute<FVector3f>(FInverseMuscleActivationBakeSchema::BoneRestCOMAttributeName, FTransformCollection::TransformGroup);
			OutResult.TotalDynamicMass = 0.0;
			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				const bool bHasMass = BoneMassSum[BoneIdx] > 0.0;
				BoneMass[BoneIdx] = float(BoneMassSum[BoneIdx]);
				BoneRestCOM[BoneIdx] = bHasMass ? FVector3f(BoneMomentSum[BoneIdx] / BoneMassSum[BoneIdx]) : FVector3f::ZeroVector;
				OutResult.TotalDynamicMass += BoneMassSum[BoneIdx];
			}
			if (OutResult.UnassignedDynamicMass > 0.0)
			{
				OutResult.Warnings.Add(FString::Printf(TEXT("A dynamic mass of %g on vertices without bone weights is not attributed to any bone and is ignored by the gravity torque."),
					OutResult.UnassignedDynamicMass));
			}
			if (OutResult.TotalDynamicMass <= 0.0)
			{
				OutResult.Warnings.Add(TEXT("No dynamic (non-kinematic) mass is attached to any bone; the gravity torque will be zero."));
			}
			return true;
		}
	} // namespace InverseMuscleActivationBakePrivate

	bool BakeInverseMuscleActivation(FManagedArrayCollection& Collection, const FInverseMuscleActivationBakeSettings& Settings, FInverseMuscleActivationBakeResult& OutResult)
	{
		using namespace InverseMuscleActivationBakePrivate;
		OutResult = FInverseMuscleActivationBakeResult();

		OutResult.bBakedStreamlinePointSkinning = BakeStreamlinePointSkinning(Collection, Settings, OutResult);
		OutResult.bBakedBoneMass = BakeBoneMass(Collection, OutResult);

		// FInverseMuscleActivationBakeSchema::DefineSchema adds every bake attribute, so a successful half also adds the other half's (empty)
		// attributes. Remove whatever was not baked, so the rig reports the missing data instead of using empty or outdated values.
		if (!OutResult.bBakedStreamlinePointSkinning)
		{
			Collection.RemoveAttribute(FInverseMuscleActivationBakeSchema::PointBoneIndicesAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
			Collection.RemoveAttribute(FInverseMuscleActivationBakeSchema::PointBoneWeightsAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName);
		}
		if (!OutResult.bBakedBoneMass)
		{
			Collection.RemoveAttribute(FInverseMuscleActivationBakeSchema::BoneMassAttributeName, FTransformCollection::TransformGroup);
			Collection.RemoveAttribute(FInverseMuscleActivationBakeSchema::BoneRestCOMAttributeName, FTransformCollection::TransformGroup);
		}

		ValidateMuscleActivationCurveNames(Collection, OutResult.Warnings);
		return OutResult.bBakedStreamlinePointSkinning && OutResult.bBakedBoneMass;
	}

	void ValidateMuscleActivationCurveNames(const FManagedArrayCollection& Collection, TArray<FString>& OutWarnings)
	{
		const GeometryCollection::Facades::FMuscleActivationFacade MuscleFacade(Collection);
		TMap<FString, int32> FirstMuscleByCurveName;
		for (int32 MuscleIdx = 0; MuscleIdx < MuscleFacade.NumMuscles(); ++MuscleIdx)
		{
			const FString CurveName = MuscleFacade.FindMuscleCurveName(MuscleIdx);
			if (CurveName.IsEmpty())
			{
				OutWarnings.Add(FString::Printf(TEXT("Muscle %d (%s) has no MuscleActivationCurveName; its activation will not be written as an animation curve."),
					MuscleIdx, *MuscleFacade.FindMuscleName(MuscleIdx)));
				continue;
			}
			if (const int32* const FirstMuscleIdx = FirstMuscleByCurveName.Find(CurveName))
			{
				OutWarnings.Add(FString::Printf(TEXT("Muscles %d (%s) and %d (%s) share the curve name \"%s\"; only one activation can be written to that curve."),
					*FirstMuscleIdx, *MuscleFacade.FindMuscleName(*FirstMuscleIdx), MuscleIdx, *MuscleFacade.FindMuscleName(MuscleIdx), *CurveName));
			}
			else
			{
				FirstMuscleByCurveName.Add(CurveName, MuscleIdx);
			}
		}
	}
} // namespace Chaos
