// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindMeshAnalyzer.h"

#if WITH_EDITOR
#include "DynamicWindSkeletalData.h"

#include "BoneWeights.h"
#include "Engine/NaniteAssemblyData.h"
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"
#include "ReferenceSkeleton.h"
#include "SkeletalMeshAttributes.h"
#include "SkinWeightsAttributesRef.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogDynamicWindMeshAnalyzer, Log, All);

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

	void IntegrateClusterTriangle(
		const int32 OwnerBone,
		const FVector3f& P0, const FVector3f& P1, const FVector3f& P2,
		TArray<float>& SignedVolumeCm3,
		TArray<float>& SurfaceAreaCm2,
		TArray<FVector3f>& MassWeightedSumCm,
		TArray<FVector3f>& AreaWeightedSumCm)
	{
		const float TriAreaCm2 = FVector3f::CrossProduct(P1 - P0, P2 - P0).Size() * 0.5f;
		const FVector3f TriCentroid = (P0 + P1 + P2) / 3.0f;
		SurfaceAreaCm2[OwnerBone]    += TriAreaCm2;
		AreaWeightedSumCm[OwnerBone] += TriCentroid * TriAreaCm2;

		const float TetVolumeCm3 = FVector3f::DotProduct(P0, FVector3f::CrossProduct(P1, P2)) / 6.0f;
		SignedVolumeCm3[OwnerBone]   += TetVolumeCm3;
		MassWeightedSumCm[OwnerBone] += (P0 + P1 + P2) * (TetVolumeCm3 / 4.0f);
	}
}

bool AnalyzeSkeletalMesh(
	const USkeletalMesh* Mesh,
	const FMeshAnalyzerSettings& Settings,
	TArray<FDynamicWindMeshBoneData>& OutBoneData,
	const FMeshAssemblySnapshot* AssemblySnapshot,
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
	// For closed clusters this gives true volume; for thin/open clusters it can give a near-zero
	// signed sweep volume, handled by the mass floor in Pass 3.
	TArray<float>     SignedVolumeCm3;
	TArray<float>     SurfaceAreaCm2;
	TArray<FVector3f> MassWeightedSumCm;
	TArray<FVector3f> AreaWeightedSumCm;
	TArray<float>     LeafAreaCm2;
	TArray<FVector3f> LeafAreaWeightedSumCm;
	SignedVolumeCm3.Init(0.0f, NumBones);
	SurfaceAreaCm2.Init(0.0f, NumBones);
	MassWeightedSumCm.Init(FVector3f::ZeroVector, NumBones);
	AreaWeightedSumCm.Init(FVector3f::ZeroVector, NumBones);
	LeafAreaCm2.Init(0.0f, NumBones);
	LeafAreaWeightedSumCm.Init(FVector3f::ZeroVector, NumBones);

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

		IntegrateClusterTriangle(OwnerBone, P0, P1, P2, SignedVolumeCm3, SurfaceAreaCm2, MassWeightedSumCm, AreaWeightedSumCm);
	}

	// === Pass 2b: fold in Nanite assembly geometry (deduplicated per unique part). ===
	if (Settings.bIncludeAssemblyGeometry && AssemblySnapshot)
	{
		struct FPartAggregate
		{
			double    AreaCm2           = 0.0;
			FVector3d AreaFirstMomentCm = FVector3d::ZeroVector;
		};

		// Precompute each unique part's aggregate a single time.
		TArray<FPartAggregate> PartAggregates;
		PartAggregates.SetNum(AssemblySnapshot->Parts.Num());

		for (int32 PartIdx = 0; PartIdx < AssemblySnapshot->Parts.Num(); ++PartIdx)
		{
			const FMeshAssemblyPartGeometry& Part = AssemblySnapshot->Parts[PartIdx];
			const FMeshDescription& PartMeshDescription = Part.MeshDescription;

			const FStaticMeshConstAttributes PartAttributes(PartMeshDescription);
			const TVertexAttributesConstRef<FVector3f> PartPositions = PartAttributes.GetVertexPositions();
			if (!PartPositions.IsValid())
			{
				continue;
			}

			FPartAggregate& Agg = PartAggregates[PartIdx];
			for (FTriangleID TriID : PartMeshDescription.Triangles().GetElementIDs())
			{
				TArrayView<const FVertexInstanceID> VertInstances = PartMeshDescription.GetTriangleVertexInstances(TriID);
				const FVector3f P0 = PartPositions[PartMeshDescription.GetVertexInstanceVertex(VertInstances[0])];
				const FVector3f P1 = PartPositions[PartMeshDescription.GetVertexInstanceVertex(VertInstances[1])];
				const FVector3f P2 = PartPositions[PartMeshDescription.GetVertexInstanceVertex(VertInstances[2])];

				const double TriAreaCm2 = FVector3f::CrossProduct(P1 - P0, P2 - P0).Size() * 0.5;
				Agg.AreaCm2           += TriAreaCm2;
				Agg.AreaFirstMomentCm += FVector3d((P0 + P1 + P2) / 3.0f) * TriAreaCm2;
			}
		}

		// Fold each node instance into its owner bone by transforming the cached part aggregate.
		for (const FMeshAssemblyNodeInstance& Node : AssemblySnapshot->Nodes)
		{
			if (!PartAggregates.IsValidIndex(Node.PartIndex))
			{
				continue;
			}
			if (Node.OwnerBoneIndex < 0 || Node.OwnerBoneIndex >= NumBones)
			{
				continue;
			}

			const int32 OwnerBone = Node.OwnerBoneIndex;
			const FVector3f BoneBind = BindPosCS[OwnerBone];
			const FMatrix44f& PartToComponent = Node.PartToComponent;

			// Uniform scale s gives det = s^3, so area (s^2) scales by det^(2/3); |det| covers mirroring.
			// Exact only for similarity transforms: under shear or non-uniform scale the area change depends
			// on each face's orientation, so no scalar is correct. Assembly placements are rigid or uniform.
			const float DetL      = PartToComponent.Determinant();
			const float AreaScale = FMath::Pow(FMath::Abs(DetL), 2.0f / 3.0f);

			const FPartAggregate& Agg = PartAggregates[Node.PartIndex];
			if (Agg.AreaCm2 > UE_KINDA_SMALL_NUMBER)
			{
				const FVector3f AreaCentroidLocal = FVector3f(Agg.AreaFirstMomentCm / Agg.AreaCm2);
				const FVector3f AreaCentroidRel   = PartToComponent.TransformPosition(AreaCentroidLocal) - BoneBind;
				const float     InstanceAreaCm2   = static_cast<float>(Agg.AreaCm2) * AreaScale;

				SurfaceAreaCm2[OwnerBone]        += InstanceAreaCm2;
				AreaWeightedSumCm[OwnerBone]    += AreaCentroidRel * InstanceAreaCm2;
				LeafAreaCm2[OwnerBone]           += InstanceAreaCm2;
				LeafAreaWeightedSumCm[OwnerBone] += AreaCentroidRel * InstanceAreaCm2;
			}
		}
	}

	// === Pass 3: convert to physical units, derive offsets and second moment. ===
	int32 GeometrylessBoneCount = 0;

	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];

		const int32 ParentIdx = RefSkeleton.GetParentIndex(BoneIdx);
		const FVector3f BindPos = BindPosCS[BoneIdx];
		const FVector3f ParentBindPos = (ParentIdx != INDEX_NONE) ? BindPosCS[ParentIdx] : FVector3f::ZeroVector;
		const float RawSegmentLengthM = (BindPos - ParentBindPos).Size() * 0.01f;
		Bone.LengthInMeters = FMath::Max(RawSegmentLengthM, 0.01f);

		const float WoodVolumeM3 = FMath::Abs(SignedVolumeCm3[BoneIdx]) * 1.0e-6f;
		const float TotalAreaM2  = SurfaceAreaCm2[BoneIdx] * 1.0e-4f;
		const float LeafAreaM2   = LeafAreaCm2[BoneIdx] * 1.0e-4f;

		Bone.DragArea = TotalAreaM2 * Settings.SurfaceToProjectedAreaScale;

		const float WoodMass = Settings.Density * WoodVolumeM3;
		const float LeafMass = (Settings.LeafArealDensity > 0.0f)
			? (Settings.LeafArealDensity * LeafAreaM2)
			: (Settings.Density * LeafAreaM2 * Settings.LeafThicknessFallback);

		const float GeometryMassKg = WoodMass + LeafMass;

		// Center of pressure: area-weighted centroid over all (wood + leaf) surface area.
		const FVector3f AreaWeightedCentroid = (SurfaceAreaCm2[BoneIdx] > UE_KINDA_SMALL_NUMBER)
			? AreaWeightedSumCm[BoneIdx] / SurfaceAreaCm2[BoneIdx]
			: FVector3f::ZeroVector;

		Bone.CenterOfPressureOffset = AreaWeightedCentroid;

		const FVector3f LeafCentroid = (LeafAreaCm2[BoneIdx] > UE_KINDA_SMALL_NUMBER)
			? LeafAreaWeightedSumCm[BoneIdx] / LeafAreaCm2[BoneIdx]
			: AreaWeightedCentroid;
		const float MinRadiusCm            = Settings.MinBoneCrossSectionRadius * 100.0f;
		const float PlausibleVolumeCm3     = 0.5f * SurfaceAreaCm2[BoneIdx] * MinRadiusCm;
		const float VolumeReliableThreshold = FMath::Max(0.1f * PlausibleVolumeCm3, UE_KINDA_SMALL_NUMBER);

		const FVector3f WoodCentroid = (FMath::Abs(SignedVolumeCm3[BoneIdx]) > VolumeReliableThreshold)
			? MassWeightedSumCm[BoneIdx] / SignedVolumeCm3[BoneIdx]
			: AreaWeightedCentroid;

		Bone.CenterOfMassOffset = (GeometryMassKg > UE_KINDA_SMALL_NUMBER)
			? (WoodCentroid * WoodMass + LeafCentroid * LeafMass) / GeometryMassKg
			: AreaWeightedCentroid;

		if (GeometryMassKg <= UE_KINDA_SMALL_NUMBER && SurfaceAreaCm2[BoneIdx] <= UE_KINDA_SMALL_NUMBER)
		{
			++GeometrylessBoneCount;
		}

		const float MinMassKg = Settings.Density * UE_PI * Settings.MinBoneCrossSectionRadius
			* Settings.MinBoneCrossSectionRadius * Bone.LengthInMeters;
		Bone.Mass = FMath::Max(GeometryMassKg, MinMassKg);

		// Inertia about own COM, uniform-rod approximation: (1/12) M L^2.
		Bone.InertiaAboutCenterOfMass = (1.0f / 12.0f) * Bone.Mass * Bone.LengthInMeters * Bone.LengthInMeters;

	}

	if (GeometrylessBoneCount > 0)
	{
		UE_LOG(LogDynamicWindMeshAnalyzer, Log,
			TEXT("DynamicWind: %d of %d bones own no skinned geometry; their mass was floored to a thin rod ")
			TEXT("(MinBoneCrossSectionRadius=%.3g m) so they do not act as free hinges."),
			GeometrylessBoneCount, NumBones, Settings.MinBoneCrossSectionRadius);
	}

	const UDynamicWindSkeletalData* SkeletalData = nullptr;
	if (Mesh)
	{
		SkeletalData = const_cast<USkeletalMesh*>(Mesh)->GetAssetUserData<UDynamicWindSkeletalData>();
	}

	auto IsTrunkBoneIdx = [SkeletalData](int32 BoneIdx) -> bool
	{
		return SkeletalData ? SkeletalData->IsTrunkBone(BoneIdx) : false;
	};

	auto GetGroupIdx = [SkeletalData](int32 BoneIdx) -> int32
	{
		return SkeletalData ? SkeletalData->GetBoneSimulationGroupIndex(BoneIdx) : 0;
	};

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

		// Cuts the path length at simulation group boundaries.
		if (GetGroupIdx(BoneIdx) == GetGroupIdx(ParentIdx))
		{
			ParentBone.LongestPathArcLength = FMath::Max(
				ParentBone.LongestPathArcLength,
				ChildBone.LengthInMeters + ChildBone.LongestPathArcLength);
		}
	}

	// === Pass 4b: convert per-bone leaf reach into longest-path-through-bone arc length. ===
	{
		TArray<float> DistFromRoot;
		DistFromRoot.Init(0.0f, NumBones);
		for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
		{
			FDynamicWindMeshBoneData& Bone = OutBoneData[BoneIdx];
			const int32 ParentIdx = RefSkeleton.GetParentIndex(BoneIdx);
			const bool bParentInSameGroup = (ParentIdx != INDEX_NONE) && (GetGroupIdx(ParentIdx) == GetGroupIdx(BoneIdx));
			DistFromRoot[BoneIdx] = (bParentInSameGroup ? DistFromRoot[ParentIdx] : 0.0f) + Bone.LengthInMeters;

			// LongestPathArcLength currently holds the leaf reach from this bone's tip (Pass 4).
			Bone.LongestPathArcLength += DistFromRoot[BoneIdx];
		}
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

bool GatherAssemblyGeometry(
	const USkeletalMesh* Mesh,
	FMeshAssemblySnapshot& OutSnapshot,
	FString* OutError)
{
	OutSnapshot.Parts.Reset();
	OutSnapshot.Nodes.Reset();

	if (!Mesh)
	{
		if (OutError) { *OutError = TEXT("Mesh is null"); }
		return false;
	}

	// No assembly data is the common case (a plain foliage skeletal mesh); succeed with an empty snapshot.
	const FNaniteAssemblyData& AssemblyData = Mesh->GetNaniteSettings().NaniteAssemblyData;
	if (!AssemblyData.IsValid())
	{
		return true;
	}

	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	const int32 NumBones = RefSkeleton.GetNum();
	if (NumBones == 0)
	{
		if (OutError) { *OutError = TEXT("Mesh has no bones"); }
		return false;
	}

	// Component-space bind pose per bone, matching the space the base-mesh analysis integrates in.
	// Reused to place BoneRelative nodes (see the weighted-bind-pose composition below).
	TArray<FMatrix44f> ComponentSpaceRefPose;
	ComponentSpaceRefPose.SetNum(NumBones);
	for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		ComponentSpaceRefPose[BoneIdx] = FMatrix44f(ComputeComponentSpaceTransform(RefSkeleton, BoneIdx).ToMatrixWithScale());
	}

	// Copy each part's source geometry. AssemblyData.Parts and the cached reference meshes are 1:1
	// by construction (RecacheNaniteAssemblyReferences fills the cache per part, in order).
	const TArray<TObjectPtr<USkeletalMesh>>& ReferenceMeshes = Mesh->GetCachedNaniteAssemblyReferences();
	const int32 NumParts = AssemblyData.Parts.Num();
	OutSnapshot.Parts.SetNum(NumParts);

	for (int32 PartIdx = 0; PartIdx < NumParts; ++PartIdx)
	{
		USkeletalMesh* PartMesh = ReferenceMeshes.IsValidIndex(PartIdx) ? ReferenceMeshes[PartIdx].Get() : nullptr;
		if (!PartMesh)
		{
			if (OutError)
			{
				*OutError = FString::Printf(TEXT("Nanite assembly part %d (%s) failed to resolve"),
					PartIdx, *AssemblyData.Parts[PartIdx].MeshObjectPath.ToString());
			}
			return false;
		}

		const FMeshDescription* PartMeshDescription = PartMesh->GetMeshDescription(0);
		if (!PartMeshDescription)
		{
			if (OutError)
			{
				*OutError = FString::Printf(TEXT("Nanite assembly part %s has no source data (Mesh Description)"),
					*PartMesh->GetName());
			}
			return false;
		}

		FMeshAssemblyPartGeometry& OutPart = OutSnapshot.Parts[PartIdx];
		OutPart.MeshDescription = *PartMeshDescription;
	}

	// Resolve each node into an owner bone and a part-local -> component-space transform.
	OutSnapshot.Nodes.Reserve(AssemblyData.Nodes.Num());
	for (const FNaniteAssemblyNode& Node : AssemblyData.Nodes)
	{
		if (!AssemblyData.Parts.IsValidIndex(Node.PartIndex))
		{
			continue;
		}

		// Owner bone = the node's dominant (max-weight) bone influence. Nodes with no valid influence
		// can't be attributed to a bone, so they're skipped for physics purposes.
		int32 OwnerBone = INDEX_NONE;
		float BestWeight = 0.0f;
		for (const FNaniteAssemblyBoneInfluence& Influence : Node.BoneInfluences)
		{
			if (Influence.BoneIndex >= 0 && Influence.BoneIndex < NumBones && Influence.BoneWeight > BestWeight)
			{
				BestWeight = Influence.BoneWeight;
				OwnerBone = Influence.BoneIndex;
			}
		}
		if (OwnerBone == INDEX_NONE)
		{
			continue;
		}

		FMatrix44f PartToComponent = Node.Transform.ToMatrixWithScale();
		if (Node.TransformSpace == ENaniteAssemblyNodeTransformSpace::BoneRelative)
		{
			float TotalWeight = 0.0f;
			for (const FNaniteAssemblyBoneInfluence& Influence : Node.BoneInfluences)
			{
				if (!FMath::IsNearlyZero(Influence.BoneWeight) && ComponentSpaceRefPose.IsValidIndex(Influence.BoneIndex))
				{
					TotalWeight += Influence.BoneWeight;
				}
			}

			if (TotalWeight > UE_KINDA_SMALL_NUMBER)
			{
				const float InvTotalWeight = 1.0f / TotalWeight;
				FMatrix44f WeightedBindPose(ForceInitToZero);
				for (const FNaniteAssemblyBoneInfluence& Influence : Node.BoneInfluences)
				{
					if (!FMath::IsNearlyZero(Influence.BoneWeight) && ComponentSpaceRefPose.IsValidIndex(Influence.BoneIndex))
					{
						WeightedBindPose += ComponentSpaceRefPose[Influence.BoneIndex] * (Influence.BoneWeight * InvTotalWeight);
					}
				}
				PartToComponent = PartToComponent * WeightedBindPose;
			}
		}

		FMeshAssemblyNodeInstance& OutNode = OutSnapshot.Nodes.AddDefaulted_GetRef();
		OutNode.PartIndex = Node.PartIndex;
		OutNode.OwnerBoneIndex = OwnerBone;
		OutNode.PartToComponent = PartToComponent;
	}

	return true;
}

} // namespace UE::DynamicWind

#endif // WITH_EDITOR
