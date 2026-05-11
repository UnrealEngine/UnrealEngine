// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindMeshAnalyzer.h"

#if WITH_EDITOR
#include "DynamicWindSkeletalData.h"

#include "BoneWeights.h"
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"
#include "ReferenceSkeleton.h"
#include "SkeletalMeshAttributes.h"
#include "SkinWeightsAttributesRef.h"
#include "StaticMeshAttributes.h"

namespace UE::DynamicWind
{

namespace
{
	/** Walk the reference skeleton's parent chain to compute a bone's component-space transform. */
	FTransform ComputeComponentSpaceTransform(const FReferenceSkeleton& RefSkeleton, int32 BoneIndex)
	{
		const TArray<FTransform>& RefBonePose = RefSkeleton.GetRefBonePose();
		FTransform Result = FTransform::Identity;
		int32 Current = BoneIndex;
		while (Current != INDEX_NONE)
		{
			Result = Result * RefBonePose[Current];
			Current = RefSkeleton.GetParentIndex(Current);
		}
		return Result;
	}
}

bool AnalyzeSkeletalMesh(
	const USkeletalMesh* Mesh,
	const FMeshAnalyzerSettings& Settings,
	TArray<FDynamicWindMeshBoneData>& OutBoneData,
	FString* OutError)
{
	OutBoneData.Reset();

	if (!Mesh)
	{
		if (OutError) { *OutError = TEXT("Mesh is null"); }
		return false;
	}

	const FMeshDescription* MeshDescription = Mesh->GetMeshDescription(0);
	if (!MeshDescription)
	{
		if (OutError) { *OutError = TEXT("Mesh has no source data (Mesh Description). Reimport with bulk data preserved."); }
		return false;
	}

	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	const int32 NumBones = RefSkeleton.GetNum();
	if (NumBones == 0)
	{
		if (OutError) { *OutError = TEXT("Mesh has no bones"); }
		return false;
	}

	OutBoneData.SetNum(NumBones);

	FSkeletalMeshConstAttributes Attributes(*MeshDescription);
	const TVertexAttributesConstRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();
	const FSkinWeightsVertexAttributesConstRef SkinWeights = Attributes.GetVertexSkinWeights();
	if (!VertexPositions.IsValid() || !SkinWeights.IsValid())
	{
		if (OutError) { *OutError = TEXT("Mesh Description missing vertex positions or skin weights"); }
		return false;
	}

	// FMeshDescription uses sparse ID containers; Num() is the count of valid elements, but
	// GetElementIDs() can yield IDs whose GetValue() exceeds Num()-1 when any element has been
	// deleted. Size by GetArraySize() (max ID + 1) so VertexToBone[VertID.GetValue()] is safe.
	const int32 VertexArraySize = MeshDescription->Vertices().GetArraySize();

	// === Pass 1: assign each vertex to its dominant bone, threshold-gated. ===
	TArray<int32> VertexToBone;
	VertexToBone.Init(INDEX_NONE, VertexArraySize);

	for (FVertexID VertID : MeshDescription->Vertices().GetElementIDs())
	{
		const FVertexBoneWeightsConst Weights = SkinWeights.Get(VertID);
		float DominantWeight = Settings.MinDominantWeight;
		int32 DominantBone = INDEX_NONE;
		for (UE::AnimationCore::FBoneWeight Weight : Weights)
		{
			const float W = Weight.GetWeight();
			if (W > DominantWeight)
			{
				DominantWeight = W;
				DominantBone = Weight.GetBoneIndex();
			}
		}
		if (DominantBone >= 0 && DominantBone < NumBones)
		{
			VertexToBone[VertID.GetValue()] = DominantBone;
		}
	}

	// === Cache component-space bind positions. ===
	TArray<FVector3f> BindPosCS;
	BindPosCS.SetNum(NumBones);
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		BindPosCS[BoneIdx] = FVector3f(ComputeComponentSpaceTransform(RefSkeleton, BoneIdx).GetLocation());
	}

	// === Pass 2: triangle-by-triangle integration per bone. ===
	// Each bone accumulates: signed volume, surface area, mass-weighted position, area-weighted
	// position. Triangles count toward a bone if at least two of its three vertices are dominantly
	// weighted to that bone.
	//
	// Volume comes from Mirtich-style tetrahedral integration against the bone's bind pose origin.
	// For closed clusters this gives true volume; for open clusters (leaf cards) it gives a
	// signed sweep volume that can be near-zero, handled by leaf-thickness fallback below.
	TArray<float>     SignedVolumeCm3;
	TArray<float>     SurfaceAreaCm2;
	TArray<FVector3f> MassWeightedSumCm;
	TArray<FVector3f> AreaWeightedSumCm;
	SignedVolumeCm3.Init(0.0f, NumBones);
	SurfaceAreaCm2.Init(0.0f, NumBones);
	MassWeightedSumCm.Init(FVector3f::ZeroVector, NumBones);
	AreaWeightedSumCm.Init(FVector3f::ZeroVector, NumBones);

	for (FTriangleID TriID : MeshDescription->Triangles().GetElementIDs())
	{
		TArrayView<const FVertexInstanceID> VertInstances = MeshDescription->GetTriangleVertexInstances(TriID);
		const FVertexID V0 = MeshDescription->GetVertexInstanceVertex(VertInstances[0]);
		const FVertexID V1 = MeshDescription->GetVertexInstanceVertex(VertInstances[1]);
		const FVertexID V2 = MeshDescription->GetVertexInstanceVertex(VertInstances[2]);

		const int32 B0 = VertexToBone[V0.GetValue()];
		const int32 B1 = VertexToBone[V1.GetValue()];
		const int32 B2 = VertexToBone[V2.GetValue()];

		int32 OwnerBone = INDEX_NONE;
		if      (B0 != INDEX_NONE && (B0 == B1 || B0 == B2)) { OwnerBone = B0; }
		else if (B1 != INDEX_NONE &&  B1 == B2)              { OwnerBone = B1; }
		if (OwnerBone == INDEX_NONE)
		{
			continue;
		}

		const FVector3f BoneBind = BindPosCS[OwnerBone];
		const FVector3f P0 = VertexPositions[V0] - BoneBind;
		const FVector3f P1 = VertexPositions[V1] - BoneBind;
		const FVector3f P2 = VertexPositions[V2] - BoneBind;

		const float TetVolumeCm3 = FVector3f::DotProduct(P0, FVector3f::CrossProduct(P1, P2)) / 6.0f;
		SignedVolumeCm3[OwnerBone] += TetVolumeCm3;
		MassWeightedSumCm[OwnerBone] += (P0 + P1 + P2) * (TetVolumeCm3 / 4.0f);

		const float TriAreaCm2 = FVector3f::CrossProduct(P1 - P0, P2 - P0).Size() * 0.5f;
		SurfaceAreaCm2[OwnerBone] += TriAreaCm2;
		AreaWeightedSumCm[OwnerBone] += ((P0 + P1 + P2) / 3.0f) * TriAreaCm2;
	}

	// === Pass 3: convert to physical units, derive offsets and second moment. ===
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];

		const int32 ParentIdx = RefSkeleton.GetParentIndex(BoneIdx);
		const FVector3f BindPos = BindPosCS[BoneIdx];
		const FVector3f ParentBindPos = (ParentIdx != INDEX_NONE) ? BindPosCS[ParentIdx] : FVector3f::ZeroVector;
		Bone.LengthInMeters = FMath::Max((BindPos - ParentBindPos).Size() * 0.01f, 0.01f);

		const float VolumeCm3   = FMath::Abs(SignedVolumeCm3[BoneIdx]);
		const float VolumeM3    = VolumeCm3 * 1.0e-6f;
		const float AreaM2      = SurfaceAreaCm2[BoneIdx] * 1.0e-4f;

		Bone.DragArea = AreaM2 * Settings.SurfaceToProjectedAreaScale;

		// Volume -> Mass. Open clusters with near-zero signed volume fall back to area x thickness.
		float EffectiveVolumeM3 = VolumeM3;
		if (EffectiveVolumeM3 < 1.0e-9f && AreaM2 > UE_KINDA_SMALL_NUMBER)
		{
			EffectiveVolumeM3 = AreaM2 * Settings.LeafThicknessFallback;
		}
		Bone.Mass = Settings.Density * EffectiveVolumeM3;

		// Center of mass and center of pressure (cluster-relative).
		// For closed clusters with consistent triangle winding, signed-volume integration gives
		// a true mass centroid. Foliage tends to have open meshes and inconsistent winding,
		// where signed volume can cancel; fall back to area-weighted centroid in that case.
		constexpr float VolumeCOMReliabilityThresholdCm3 = 1.0f;
		const bool bVolumeCOMReliable =
			FMath::Abs(SignedVolumeCm3[BoneIdx]) > VolumeCOMReliabilityThresholdCm3 &&
			VolumeCm3 > UE_KINDA_SMALL_NUMBER;

		const FVector3f AreaWeightedCentroid = (SurfaceAreaCm2[BoneIdx] > UE_KINDA_SMALL_NUMBER)
			? AreaWeightedSumCm[BoneIdx] / SurfaceAreaCm2[BoneIdx]
			: FVector3f::ZeroVector;

		Bone.CenterOfMassOffset = bVolumeCOMReliable
			? (MassWeightedSumCm[BoneIdx] / SignedVolumeCm3[BoneIdx])
			: AreaWeightedCentroid;

		Bone.CenterOfPressureOffset = AreaWeightedCentroid;

		// Inertia about own COM, uniform-rod approximation: (1/12) M L^2.
		Bone.InertiaAboutCenterOfMass = (1.0f / 12.0f) * Bone.Mass * Bone.LengthInMeters * Bone.LengthInMeters;
	}

	// === Pass 4: bottom-up subtree compounding. ===
	// Walk bones in reverse so children are fully resolved before their parent. Each bone
	// starts with its own self values stored in subtree slots; reverse pass merges every
	// child's subtree into its parent's via parallel-axis-around-combined-COM math. Drag
	// area + drag-weighted CoP accumulate (area-weighted for CoP, mass-weighted for COM).
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];
		Bone.SubtreeMass                   = Bone.Mass;
		Bone.SubtreeDragArea               = Bone.DragArea;
		Bone.SubtreeInertiaAboutCOM        = Bone.InertiaAboutCenterOfMass;
		Bone.SubtreeCenterOfMassOffset   = (BindPosCS[BoneIdx] + Bone.CenterOfMassOffset) * Bone.Mass;
		Bone.SubtreeCenterOfPressureOffset = (BindPosCS[BoneIdx] + Bone.CenterOfPressureOffset) * Bone.DragArea;
	}

	for (int32 BoneIdx = NumBones - 1; BoneIdx >= 0; --BoneIdx)
	{
		const int32 ParentIdx = RefSkeleton.GetParentIndex(BoneIdx);
		if (ParentIdx == INDEX_NONE)
		{
			continue;
		}

		FDynamicWindMeshBoneData& ChildBone  = OutBoneData[BoneIdx];
		FDynamicWindMeshBoneData& ParentBone = OutBoneData[ParentIdx];

		const float ParentMass = ParentBone.SubtreeMass;
		const float ChildMass  = ChildBone.SubtreeMass;
		const float NewMass    = ParentMass + ChildMass;

		if (NewMass > UE_KINDA_SMALL_NUMBER)
		{
			const FVector3f ParentSumCm = ParentBone.SubtreeCenterOfMassOffset;
			const FVector3f ChildSumCm  = ChildBone.SubtreeCenterOfMassOffset;
			const FVector3f NewSumCm    = ParentSumCm + ChildSumCm;
			const FVector3f NewCOMCm    = NewSumCm / NewMass;

			const FVector3f ParentCOMCm = (ParentMass > UE_KINDA_SMALL_NUMBER) ? (ParentSumCm / ParentMass) : NewCOMCm;
			const FVector3f ChildCOMCm  = (ChildMass  > UE_KINDA_SMALL_NUMBER) ? (ChildSumCm  / ChildMass)  : NewCOMCm;

			const float DistSqParentM = FVector3f::DistSquared(ParentCOMCm, NewCOMCm) * 1.0e-4f;
			const float DistSqChildM  = FVector3f::DistSquared(ChildCOMCm,  NewCOMCm) * 1.0e-4f;

			ParentBone.SubtreeInertiaAboutCOM =
				  ParentBone.SubtreeInertiaAboutCOM + ParentMass * DistSqParentM
				+ ChildBone.SubtreeInertiaAboutCOM  + ChildMass  * DistSqChildM;

			ParentBone.SubtreeMass                 = NewMass;
			ParentBone.SubtreeCenterOfMassOffset = NewSumCm;
		}

		ParentBone.SubtreeDragArea               += ChildBone.SubtreeDragArea;
		ParentBone.SubtreeCenterOfPressureOffset += ChildBone.SubtreeCenterOfPressureOffset;
	}

	// Convert mass- and area-weighted absolute sums to bone-relative offsets.
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];
		if (Bone.SubtreeMass > UE_KINDA_SMALL_NUMBER)
		{
			Bone.SubtreeCenterOfMassOffset = (Bone.SubtreeCenterOfMassOffset / Bone.SubtreeMass) - BindPosCS[BoneIdx];
		}
		if (Bone.SubtreeDragArea > UE_KINDA_SMALL_NUMBER)
		{
			Bone.SubtreeCenterOfPressureOffset = (Bone.SubtreeCenterOfPressureOffset / Bone.SubtreeDragArea) - BindPosCS[BoneIdx];
		}
	}

	// === Pass 5: incremental subtree fields. ===
	// For each bone, compute the subtree contribution that this bone alone introduces —
	// excluding the next trunk-child's subtree (since that child carries its own load).
	// This distributes wind load along the trunk chain without multiplying force at every joint.
	// Non-trunk bones use their own local self values (not subtree aggregates).
	TArray<int32> NextTrunkChild;
	NextTrunkChild.Init(INDEX_NONE, NumBones);
	// Look up trunk-child via the SkeletalData asset on this mesh, if any. The skeletal
	// data tells us which bones are trunk; without it, the analyzer treats every bone
	// as non-trunk and Incremental == Subtree.
	const UDynamicWindSkeletalData* SkeletalData = nullptr;
	if (Mesh)
	{
		SkeletalData = const_cast<USkeletalMesh*>(Mesh)->GetAssetUserData<UDynamicWindSkeletalData>();
	}

	auto IsTrunkBoneIdx = [SkeletalData](int32 BoneIdx) -> bool
	{
		return SkeletalData ? SkeletalData->IsTrunkBone(BoneIdx) : false;
	};

	if (SkeletalData)
	{
		for (int32 ChildIdx = 0; ChildIdx < NumBones; ++ChildIdx)
		{
			if (!IsTrunkBoneIdx(ChildIdx))
			{
				continue;
			}
			const int32 ParentIdx = RefSkeleton.GetParentIndex(ChildIdx);
			if (ParentIdx != INDEX_NONE && IsTrunkBoneIdx(ParentIdx) && NextTrunkChild[ParentIdx] == INDEX_NONE)
			{
				NextTrunkChild[ParentIdx] = ChildIdx;
			}
		}
	}

	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];
		const int32 ParentIdx     = RefSkeleton.GetParentIndex(BoneIdx);
		const FVector3f BindPosCm = BindPosCS[BoneIdx];

		const int32 TrunkChildIdx = NextTrunkChild[BoneIdx];
		const bool bHasTrunkChild = (TrunkChildIdx != INDEX_NONE);

		if (bHasTrunkChild)
		{
			const FDynamicWindMeshBoneData& Child   = OutBoneData[TrunkChildIdx];
			const FVector3f ChildBindPosCm          = BindPosCS[TrunkChildIdx];

			Bone.IncrementalMass     = FMath::Max(Bone.SubtreeMass     - Child.SubtreeMass,     0.0f);
			Bone.IncrementalDragArea = FMath::Max(Bone.SubtreeDragArea - Child.SubtreeDragArea, 0.0f);

			const FVector3f SubtreeCoMAbs = BindPosCm        + Bone.SubtreeCenterOfMassOffset;
			const FVector3f SubtreeCoPAbs = BindPosCm        + Bone.SubtreeCenterOfPressureOffset;
			const FVector3f ChildCoMAbs   = ChildBindPosCm   + Child.SubtreeCenterOfMassOffset;
			const FVector3f ChildCoPAbs   = ChildBindPosCm   + Child.SubtreeCenterOfPressureOffset;

			const FVector3f IncrementalCoMSum = (SubtreeCoMAbs * Bone.SubtreeMass)     - (ChildCoMAbs * Child.SubtreeMass);
			const FVector3f IncrementalCoPSum = (SubtreeCoPAbs * Bone.SubtreeDragArea) - (ChildCoPAbs * Child.SubtreeDragArea);

			Bone.IncrementalCenterOfMassOffset = (Bone.IncrementalMass > UE_KINDA_SMALL_NUMBER)
				? (IncrementalCoMSum / Bone.IncrementalMass) - BindPosCm
				: Bone.CenterOfMassOffset;

			Bone.IncrementalCenterOfPressureOffset = (Bone.IncrementalDragArea > UE_KINDA_SMALL_NUMBER)
				? (IncrementalCoPSum / Bone.IncrementalDragArea) - BindPosCm
				: Bone.CenterOfPressureOffset;

			// Compute incremental inertia about the parent joint directly: I_full - I_child,
			// where each is shifted to the joint via parallel axis. Inertia is additive about
			// a fixed point, so subtraction in joint-space is valid and avoids the COM-shift dance.
			const FVector3f ParentBindPosCm = (ParentIdx != INDEX_NONE) ? BindPosCS[ParentIdx] : FVector3f::ZeroVector;

			const FVector3f SubtreeCOMAbs = BindPosCm + Bone.SubtreeCenterOfMassOffset;
			const float DistSqSubtreeToJoint_m = FVector3f::DistSquared(SubtreeCOMAbs, ParentBindPosCm) * 0.0001f;
			const float SubtreeIAboutJoint = Bone.SubtreeInertiaAboutCOM + Bone.SubtreeMass * DistSqSubtreeToJoint_m;

			const float DistSqChildToJoint_m = FVector3f::DistSquared(ChildCoMAbs, ParentBindPosCm) * 0.0001f;
			const float ChildIAboutJoint = Child.SubtreeInertiaAboutCOM + Child.SubtreeMass * DistSqChildToJoint_m;

			Bone.IncrementalInertiaAboutJoint = FMath::Max(SubtreeIAboutJoint - ChildIAboutJoint, 0.0f);
		}
		else if (IsTrunkBoneIdx(BoneIdx))
		{
			// Trunk leaf (no trunk continuation): the whole crown above this trunk segment
			// is its incremental load. Set Incremental = full subtree.
			Bone.IncrementalMass                       = Bone.SubtreeMass;
			Bone.IncrementalDragArea                   = Bone.SubtreeDragArea;
			Bone.IncrementalCenterOfMassOffset         = Bone.SubtreeCenterOfMassOffset;
			Bone.IncrementalCenterOfPressureOffset     = Bone.SubtreeCenterOfPressureOffset;

			const FVector3f ParentBindPosCm = (ParentIdx != INDEX_NONE) ? BindPosCS[ParentIdx] : FVector3f::ZeroVector;
			const FVector3f SubtreeCoMAbs   = BindPosCm + Bone.SubtreeCenterOfMassOffset;
			const float DistSqToJoint_m     = FVector3f::DistSquared(SubtreeCoMAbs, ParentBindPosCm) * 0.0001f;
			Bone.IncrementalInertiaAboutJoint = Bone.SubtreeInertiaAboutCOM + Bone.SubtreeMass * DistSqToJoint_m;
		}
		else
		{
			// Non-trunk: incremental = local self values only. Matches the documented contract
			// in DynamicWindSkeletalData.h and prevents future consumers from accidentally
			// double-counting branch subtree mass through the Incremental fields.
			Bone.IncrementalMass                       = Bone.Mass;
			Bone.IncrementalDragArea                   = Bone.DragArea;
			Bone.IncrementalCenterOfMassOffset         = Bone.CenterOfMassOffset;
			Bone.IncrementalCenterOfPressureOffset     = Bone.CenterOfPressureOffset;

			const FVector3f ParentBindPosCm = (ParentIdx != INDEX_NONE) ? BindPosCS[ParentIdx] : FVector3f::ZeroVector;
			const FVector3f LocalCOMAbs     = BindPosCm + Bone.CenterOfMassOffset;
			const float DistSqToJoint_m     = FVector3f::DistSquared(LocalCOMAbs, ParentBindPosCm) * 0.0001f;
			Bone.IncrementalInertiaAboutJoint = Bone.InertiaAboutCenterOfMass + Bone.Mass * DistSqToJoint_m;
		}
	}

	// === Pass 6: per-bone shedding coefficient. ===
	// Effective oscillatory shedding coefficient for vortex-shedding-induced lateral
	// forcing. Geometry-coupled tuning value, not a strict aerodynamic constant.
	// Trunk bones approximate as smooth cylinders; non-trunk bones split by area-per-length
	// into bluff/leafy clusters vs slender twigs.
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];

		if (IsTrunkBoneIdx(BoneIdx))
		{
			Bone.SheddingCoefficient = 0.2f;  // smooth cylinder
		}
		else
		{
			const float LengthSq = Bone.LengthInMeters * Bone.LengthInMeters;
			const float AreaPerLengthSquared = (LengthSq > UE_KINDA_SMALL_NUMBER)
				? Bone.DragArea / LengthSq
				: 0.0f;
			Bone.SheddingCoefficient = (AreaPerLengthSquared > 1.0f)
				? 1.2f   // leafy cluster (high A/L^2): bluff body with sharp edges, sheds hard
				: 0.5f;  // twig: cylindrical, moderate sharp-edge effects
		}
	}

	return true;
}

} // namespace UE::DynamicWind

#endif // WITH_EDITOR
