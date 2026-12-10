// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InverseMuscleActivationPoseEvaluator.h"

#include "AnimNode_InverseMuscleActivation.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationBake.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Chaos::Deformable
{
	namespace InverseMuscleActivationPoseEvaluatorPrivate
	{
		struct FRigCacheEntry
		{
			TWeakPtr<const FManagedArrayCollection> Collection;
			bool bClampToOne = true;
			bool bBakeIfMissing = true;
			TWeakPtr<const ::Chaos::FInverseMuscleActivationRig> Rig;
		};

		static FCriticalSection& GetRigCacheLock()
		{
			static FCriticalSection RigCacheLock;
			return RigCacheLock;
		}

		static TArray<FRigCacheEntry>& GetRigCache()
		{
			static TArray<FRigCacheEntry> RigCache;
			return RigCache;
		}

		static TSharedPtr<const ::Chaos::FInverseMuscleActivationRig> BuildRig(const FManagedArrayCollection& Collection, bool bClampToOne, bool bBakeIfMissing)
		{
			TSharedRef<::Chaos::FInverseMuscleActivationRig> NewRig = MakeShared<::Chaos::FInverseMuscleActivationRig>();
			if (!::Chaos::FInverseMuscleActivationRig::BuildFromCollection(Collection, bClampToOne, *NewRig))
			{
				UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: the collection has no valid inverse muscle activation setup (muscles, fiber streamlines and enabled joints are required).");
				return nullptr;
			}
			if (!NewRig->HasStreamlinePointSkinning() || !NewRig->HasBoneMass())
			{
				if (!bBakeIfMissing)
				{
					UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: the collection lacks the BakeInverseMuscleActivation data; add that node to the dataflow graph.");
					return NewRig->HasStreamlinePointSkinning() ? TSharedPtr<const ::Chaos::FInverseMuscleActivationRig>(NewRig) : nullptr;
				}

				FManagedArrayCollection BakedCollection(Collection);
				::Chaos::FInverseMuscleActivationBakeResult BakeResult;
				::Chaos::BakeInverseMuscleActivation(BakedCollection, ::Chaos::FInverseMuscleActivationBakeSettings(), BakeResult);
				UE_LOGF(LogInverseMuscleActivation, Display, "Inverse muscle activation: the collection lacks the BakeInverseMuscleActivation data; baked it at load time. Add the node to the dataflow graph to avoid this cost.");
				for (const FString& Warning : BakeResult.Warnings)
				{
					UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation bake: %ls", *Warning);
				}
				if (!::Chaos::FInverseMuscleActivationRig::BuildFromCollection(BakedCollection, bClampToOne, *NewRig) || !NewRig->HasStreamlinePointSkinning())
				{
					return nullptr;
				}
			}
			return NewRig;
		}

		/** Returns the rig for a collection, sharing it between every evaluator that reads the same collection with the same settings. */
		static TSharedPtr<const ::Chaos::FInverseMuscleActivationRig> AcquireRig(const TSharedRef<const FManagedArrayCollection>& Collection, bool bClampToOne, bool bBakeIfMissing)
		{
			auto FindEntry = [&Collection, bClampToOne, bBakeIfMissing](TArray<FRigCacheEntry>& RigCache) -> TSharedPtr<const ::Chaos::FInverseMuscleActivationRig>
			{
				RigCache.RemoveAllSwap([](const FRigCacheEntry& Entry) { return !Entry.Collection.IsValid() || !Entry.Rig.IsValid(); });
				for (const FRigCacheEntry& Entry : RigCache)
				{
					if (Entry.Collection.Pin().Get() == &Collection.Get() && Entry.bClampToOne == bClampToOne && Entry.bBakeIfMissing == bBakeIfMissing)
					{
						return Entry.Rig.Pin();
					}
				}
				return nullptr;
			};

			{
				FScopeLock Lock(&GetRigCacheLock());
				if (TSharedPtr<const ::Chaos::FInverseMuscleActivationRig> CachedRig = FindEntry(GetRigCache()))
				{
					return CachedRig;
				}
			}

			// Built outside the lock: a rig build (and a runtime bake) can take a while on large collections.
			TSharedPtr<const ::Chaos::FInverseMuscleActivationRig> NewRig = BuildRig(*Collection, bClampToOne, bBakeIfMissing);
			if (!NewRig.IsValid())
			{
				return nullptr;
			}

			FScopeLock Lock(&GetRigCacheLock());
			if (TSharedPtr<const ::Chaos::FInverseMuscleActivationRig> CachedRig = FindEntry(GetRigCache()))
			{
				return CachedRig;
			}
			GetRigCache().Add({ Collection.ToWeakPtr(), bClampToOne, bBakeIfMissing, NewRig });
			return NewRig;
		}
	} // namespace InverseMuscleActivationPoseEvaluatorPrivate

	void FInverseMuscleActivationPoseEvaluator::RefreshRig(
		const UDeformableAsset* DeformableAsset,
		int32 ModelIndex,
		int32 CollectionLODIndex,
		bool bClampActivationToOne,
		bool bBakeIfMissing,
		const FString& CurveNamePrefix,
		const TMap<FName, FName>& CurveNameOverrides)
	{
		TSharedPtr<const FManagedArrayCollection> Collection;
		if (DeformableAsset && ModelIndex >= 0 && ModelIndex < DeformableAsset->GetNumSimulationModels())
		{
			if (DeformableAsset->GetAssetType(ModelIndex) != EChaosDeformablePieceAssetType::Flesh)
			{
				UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: model %d of '%ls' is not a flesh model.", ModelIndex, *DeformableAsset->GetName());
			}
			else
			{
				const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = DeformableAsset->GetCollections(ModelIndex);
				if (Collections.IsValidIndex(CollectionLODIndex))
				{
					Collection = Collections[CollectionLODIndex];
				}
				else
				{
					UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: model %d of '%ls' has no collection LOD %d.", ModelIndex, *DeformableAsset->GetName(), CollectionLODIndex);
				}
			}
		}
		else if (DeformableAsset)
		{
			UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: '%ls' has no model %d.", *DeformableAsset->GetName(), ModelIndex);
		}
		RefreshRig(Collection, bClampActivationToOne, bBakeIfMissing, CurveNamePrefix, CurveNameOverrides);
	}

	void FInverseMuscleActivationPoseEvaluator::RefreshRig(
		const TSharedPtr<const FManagedArrayCollection>& Collection,
		bool bClampActivationToOne,
		bool bBakeIfMissing,
		const FString& CurveNamePrefix,
		const TMap<FName, FName>& CurveNameOverrides)
	{
		using namespace InverseMuscleActivationPoseEvaluatorPrivate;

		if (!Collection.IsValid())
		{
			Rig.Reset();
			RigSourceCollection.Reset();
			MuscleOutputCurveNames.Reset();
			bBonesValid = false;
			return;
		}
		if (Rig.IsValid() && RigSourceCollection.Pin().Get() == Collection.Get() && bRigClampToOne == bClampActivationToOne && bRigBakeIfMissing == bBakeIfMissing)
		{
			return;
		}

		Rig = AcquireRig(Collection.ToSharedRef(), bClampActivationToOne, bBakeIfMissing);
		RigSourceCollection = Collection;
		bRigClampToOne = bClampActivationToOne;
		bRigBakeIfMissing = bBakeIfMissing;
		bBonesValid = false;
		bWarnedMissingBones = false;
		bWarnedUnresolvedForceBone = false;
		bWarnedSolveFailed = false;

		MuscleOutputCurveNames.Reset();
		if (Rig.IsValid())
		{
			MuscleOutputCurveNames.Reserve(Rig->NumMuscles);
			for (const FName MuscleCurveName : Rig->MuscleCurveName)
			{
				FName OutputCurveName = NAME_None;
				if (!MuscleCurveName.IsNone())
				{
					const FName* const Override = CurveNameOverrides.Find(MuscleCurveName);
					OutputCurveName = (Override && !Override->IsNone()) ? *Override
						: (CurveNamePrefix.IsEmpty() ? MuscleCurveName : FName(CurveNamePrefix + MuscleCurveName.ToString()));
				}
				MuscleOutputCurveNames.Add(OutputCurveName);
			}
		}
		MuscleEnabled.Reset(MuscleOutputCurveNames.Num());
		for (const FName OutputCurveName : MuscleOutputCurveNames)
		{
			MuscleEnabled.Add(!OutputCurveName.IsNone());
		}
	}

	void FInverseMuscleActivationPoseEvaluator::CacheBoneMapping(const FBoneContainer& RequiredBones)
	{
		bBonesValid = false;
		ResolvedForceBones.Reset();
		if (!Rig.IsValid())
		{
			return;
		}
		const ::Chaos::FInverseMuscleActivationRig& RigRef = *Rig;
		const int32 NumCompactBones = RequiredBones.GetCompactPoseNumBones();

		// Reference pose in component space, for the rest-to-pose skinning matrices.
		const TArray<FCompactPoseBoneIndex>& CompactParents = RequiredBones.GetCompactPoseParentBoneArray();
		TArray<FTransform> RefComponentSpace;
		RefComponentSpace.SetNumUninitialized(NumCompactBones);
		for (int32 CompactIdx = 0; CompactIdx < NumCompactBones; ++CompactIdx)
		{
			const FTransform& RefLocal = RequiredBones.GetRefPoseTransform(FCompactPoseBoneIndex(CompactIdx));
			const FCompactPoseBoneIndex ParentIndex = CompactParents[CompactIdx];
			RefComponentSpace[CompactIdx] = ParentIndex.IsValid() ? RefLocal * RefComponentSpace[ParentIndex.GetInt()] : RefLocal;
		}

		// Direct name mapping.
		CompactToCollectionBone.Init(INDEX_NONE, NumCompactBones);
		CollectionBoneCompactIndex.Init(FCompactPoseBoneIndex(INDEX_NONE), RigRef.NumBones);
		CollectionBoneInvRefComponentMatrix.Init(FMatrix::Identity, RigRef.NumBones);
		TArray<bool> bDirectlyMapped;
		bDirectlyMapped.Init(false, RigRef.NumBones);
		TArray<FName> MissingBoneNames;
		for (int32 BoneIdx = 0; BoneIdx < RigRef.NumBones; ++BoneIdx)
		{
			const FName BoneName = RigRef.BoneName[BoneIdx];
			const int32 MeshBoneIndex = BoneName.IsNone() ? INDEX_NONE : RequiredBones.GetPoseBoneIndexForBoneName(BoneName);
			const FCompactPoseBoneIndex CompactIndex = (MeshBoneIndex != INDEX_NONE) ? RequiredBones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshBoneIndex)) : FCompactPoseBoneIndex(INDEX_NONE);
			if (CompactIndex.IsValid())
			{
				CollectionBoneCompactIndex[BoneIdx] = CompactIndex;
				CollectionBoneInvRefComponentMatrix[BoneIdx] = RefComponentSpace[CompactIndex.GetInt()].ToMatrixWithScale().Inverse();
				CompactToCollectionBone[CompactIndex.GetInt()] = BoneIdx;
				bDirectlyMapped[BoneIdx] = true;
			}
			else
			{
				MissingBoneNames.Add(BoneName);
			}
		}

		// Collection bones missing from the pose (absent from the skeleton or removed by LOD) rigidly follow their closest mapped ancestor.
		for (int32 BoneIdx = 0; BoneIdx < RigRef.NumBones; ++BoneIdx)
		{
			if (bDirectlyMapped[BoneIdx])
			{
				continue;
			}
			int32 AncestorIdx = RigRef.BoneParent.IsValidIndex(BoneIdx) ? RigRef.BoneParent[BoneIdx] : INDEX_NONE;
			for (int32 Depth = 0; Depth < RigRef.NumBones && AncestorIdx != INDEX_NONE && !bDirectlyMapped[AncestorIdx]; ++Depth)
			{
				AncestorIdx = RigRef.BoneParent.IsValidIndex(AncestorIdx) ? RigRef.BoneParent[AncestorIdx] : INDEX_NONE;
			}
			if (bDirectlyMapped.IsValidIndex(AncestorIdx) && bDirectlyMapped[AncestorIdx])
			{
				CollectionBoneCompactIndex[BoneIdx] = CollectionBoneCompactIndex[AncestorIdx];
				CollectionBoneInvRefComponentMatrix[BoneIdx] = CollectionBoneInvRefComponentMatrix[AncestorIdx];
			}
		}

		bool bAllJointsMapped = true;
		for (const int32 JointBoneIdx : RigRef.JointBoneIndices)
		{
			bAllJointsMapped = bAllJointsMapped && bDirectlyMapped.IsValidIndex(JointBoneIdx) && bDirectlyMapped[JointBoneIdx];
		}

		if (MissingBoneNames.Num() > 0 && !bWarnedMissingBones)
		{
			FString MissingList;
			for (int32 MissingIdx = 0; MissingIdx < FMath::Min(MissingBoneNames.Num(), 8); ++MissingIdx)
			{
				MissingList += (MissingIdx > 0 ? TEXT(", ") : TEXT("")) + MissingBoneNames[MissingIdx].ToString();
			}
			UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: %d collection bones are not in the pose (%ls%ls); they follow their closest mapped ancestor.%ls",
				MissingBoneNames.Num(), *MissingList, MissingBoneNames.Num() > 8 ? TEXT(", ...") : TEXT(""),
				bAllJointsMapped ? TEXT("") : TEXT(" Some enabled joint bones are missing, so the solve is skipped."));
			bWarnedMissingBones = true;
		}

		bBonesValid = bAllJointsMapped;
	}

	void FInverseMuscleActivationPoseEvaluator::ResolveExternalForceBones(const FBoneContainer& RequiredBones, TConstArrayView<FInverseMuscleActivationExternalForce> ExternalForces)
	{
		bool bUpToDate = ResolvedForceBones.Num() == ExternalForces.Num();
		for (int32 ForceIdx = 0; bUpToDate && ForceIdx < ExternalForces.Num(); ++ForceIdx)
		{
			bUpToDate = ResolvedForceBones[ForceIdx].BoneName == ExternalForces[ForceIdx].BoneName;
		}
		if (bUpToDate)
		{
			return;
		}

		const TArray<FCompactPoseBoneIndex>& CompactParents = RequiredBones.GetCompactPoseParentBoneArray();
		ResolvedForceBones.SetNum(ExternalForces.Num());
		for (int32 ForceIdx = 0; ForceIdx < ExternalForces.Num(); ++ForceIdx)
		{
			FResolvedForceBone& ForceBone = ResolvedForceBones[ForceIdx];
			ForceBone.BoneName = ExternalForces[ForceIdx].BoneName;
			const int32 MeshBoneIndex = ForceBone.BoneName.IsNone() ? INDEX_NONE : RequiredBones.GetPoseBoneIndexForBoneName(ForceBone.BoneName);
			ForceBone.CompactIndex = (MeshBoneIndex != INDEX_NONE) ? RequiredBones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshBoneIndex)) : FCompactPoseBoneIndex(INDEX_NONE);
			ForceBone.CollectionBoneIndex = INDEX_NONE;

			// A force on a bone outside the collection (e.g. a prop or IK bone under the hand) loads the joints of its closest collection ancestor.
			FCompactPoseBoneIndex CompactIndex = ForceBone.CompactIndex;
			while (CompactIndex.IsValid() && CompactToCollectionBone.IsValidIndex(CompactIndex.GetInt()))
			{
				if (CompactToCollectionBone[CompactIndex.GetInt()] != INDEX_NONE)
				{
					ForceBone.CollectionBoneIndex = CompactToCollectionBone[CompactIndex.GetInt()];
					break;
				}
				CompactIndex = CompactParents[CompactIndex.GetInt()];
			}
		}
	}

	bool FInverseMuscleActivationPoseEvaluator::Evaluate(
		const FCompactPose& Pose,
		const FTransform& ComponentTransform,
		const FVector& Gravity,
		TConstArrayView<FInverseMuscleActivationExternalForce> ExternalForces,
		float BoneMassScale,
		const ::Chaos::FInverseMuscleActivationSolveOptions& SolveOptions,
		::Chaos::FInverseMuscleActivationDiagnostics* OutDiagnostics)
	{
		if (!IsReady())
		{
			return false;
		}
		const ::Chaos::FInverseMuscleActivationRig& RigRef = *Rig;
		const FBoneContainer& RequiredBones = Pose.GetBoneContainer();

		// Everything below is in component space. The in-solver path works in solver local space (ComponentToLocalSpace, including the
		// inverse LocalSpaceScale); torques are not frame invariant under scaling, so the two paths only agree for an unscaled local space.
		FCSPose<FCompactPose> ComponentSpacePose;
		ComponentSpacePose.InitPose(Pose);

		BoneRefToComponent.SetNumUninitialized(RigRef.NumBones);
		for (int32 BoneIdx = 0; BoneIdx < RigRef.NumBones; ++BoneIdx)
		{
			const FCompactPoseBoneIndex CompactIndex = CollectionBoneCompactIndex[BoneIdx];
			if (CompactIndex.IsValid())
			{
				// UE row-vector order: rest component space -> bone space (inverse reference pose) -> posed component space.
				BoneRefToComponent[BoneIdx] = FMatrix44f(CollectionBoneInvRefComponentMatrix[BoneIdx] * ComponentSpacePose.GetComponentSpaceTransform(CompactIndex).ToMatrixWithScale());
			}
			else
			{
				BoneRefToComponent[BoneIdx] = FMatrix44f::Identity;
			}
		}

		JointPivots.SetNumUninitialized(RigRef.NumJoints);
		for (int32 JointIdx = 0; JointIdx < RigRef.NumJoints; ++JointIdx)
		{
			// CacheBoneMapping only validates the bones when every joint bone maps directly onto the pose.
			const FCompactPoseBoneIndex CompactIndex = CollectionBoneCompactIndex[RigRef.JointBoneIndices[JointIdx]];
			JointPivots[JointIdx] = FVector3f(ComponentSpacePose.GetComponentSpaceTransform(CompactIndex).GetLocation());
		}

		// Hinge axis: normal of the plane through the parent bone, the joint and the distal bone; near a straight joint, the parent's local Z.
		JointHingeAxis.Init(FVector3f::ZeroVector, HingeJointDistalBone.IsEmpty() ? 0 : RigRef.NumJoints);
		for (int32 JointIdx = 0; JointIdx < JointHingeAxis.Num(); ++JointIdx)
		{
			const FName* const DistalBoneName = HingeJointDistalBone.Find(RigRef.BoneName[RigRef.JointBoneIndices[JointIdx]]);
			const int32 DistalMeshIndex = DistalBoneName ? RequiredBones.GetPoseBoneIndexForBoneName(*DistalBoneName) : INDEX_NONE;
			const FCompactPoseBoneIndex DistalIndex = (DistalMeshIndex != INDEX_NONE) ? RequiredBones.MakeCompactPoseIndex(FMeshPoseBoneIndex(DistalMeshIndex)) : FCompactPoseBoneIndex(INDEX_NONE);
			const FCompactPoseBoneIndex JointIndex = CollectionBoneCompactIndex[RigRef.JointBoneIndices[JointIdx]];
			const FCompactPoseBoneIndex ParentIndex = RequiredBones.GetParentBoneIndex(JointIndex);
			if (!DistalIndex.IsValid() || !ParentIndex.IsValid())
			{
				continue;
			}
			const FTransform& ParentTransform = ComponentSpacePose.GetComponentSpaceTransform(ParentIndex);
			const FVector Joint = ComponentSpacePose.GetComponentSpaceTransform(JointIndex).GetLocation();
			const FVector Proximal = (Joint - ParentTransform.GetLocation()).GetSafeNormal();
			const FVector Distal = (ComponentSpacePose.GetComponentSpaceTransform(DistalIndex).GetLocation() - Joint).GetSafeNormal();
			const FVector Normal = FVector::CrossProduct(Proximal, Distal);
			constexpr double MinSinAngle = 0.25;  // About 15 degrees of flexion.
			JointHingeAxis[JointIdx] = FVector3f(Normal.Size() > MinSinAngle ? Normal.GetSafeNormal() : ParentTransform.TransformVectorNoScale(FVector::ZAxisVector));
		}

		ComponentGravity = ComponentTransform.InverseTransformVectorNoScale(Gravity);

		ResolveExternalForceBones(RequiredBones, ExternalForces);
		PointForces.Reset();
		for (int32 ForceIdx = 0; ForceIdx < ExternalForces.Num(); ++ForceIdx)
		{
			const FInverseMuscleActivationExternalForce& ExternalForce = ExternalForces[ForceIdx];
			const FResolvedForceBone& ForceBone = ResolvedForceBones[ForceIdx];
			if (!ForceBone.CompactIndex.IsValid() || ForceBone.CollectionBoneIndex == INDEX_NONE)
			{
				if (!bWarnedUnresolvedForceBone && !ExternalForce.BoneName.IsNone())
				{
					UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: external force bone '%ls' is not in the pose or has no ancestor in the deformable collection; the force is ignored.",
						*ExternalForce.BoneName.ToString());
					bWarnedUnresolvedForceBone = true;
				}
				continue;
			}
			const FTransform& BoneTransform = ComponentSpacePose.GetComponentSpaceTransform(ForceBone.CompactIndex);
			FVector ComponentForce = (ExternalForce.ForceSpace == EInverseMuscleActivationForceSpace::World)
				? ComponentTransform.InverseTransformVectorNoScale(ExternalForce.Force)
				: ExternalForce.Force;
			ComponentForce += double(ExternalForce.HeldMass) * ComponentGravity;

			::Chaos::FInverseMuscleActivationPointForce& PointForce = PointForces.AddDefaulted_GetRef();
			PointForce.BoneIndex = ForceBone.CollectionBoneIndex;
			PointForce.Force = FVector3f(ComponentForce);
			PointForce.ApplicationPoint = FVector3f(BoneTransform.TransformPosition(ExternalForce.LocalOffset));
		}

		::Chaos::FInverseMuscleActivationSolveOptions Options = SolveOptions;
		if (Options.MuscleEnabled.IsEmpty())
		{
			Options.MuscleEnabled = MuscleEnabled;
		}
		if (Options.JointHingeAxis.IsEmpty())
		{
			Options.JointHingeAxis = JointHingeAxis;
		}
		if (!PoseSolver.Solve(RigRef, BoneRefToComponent, JointPivots, FVector3f(ComponentGravity * double(BoneMassScale)), PointForces, Options, OutDiagnostics))
		{
			UE_CLOGF(!bWarnedSolveFailed, LogInverseMuscleActivation, Warning, "Inverse muscle activation: the solve failed; curves are passed through.");
			bWarnedSolveFailed = true;
			return false;
		}
		return true;
	}
} // namespace UE::Chaos::Deformable
