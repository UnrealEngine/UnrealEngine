// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PVMeshSkinning.h"

#include "Helpers/PVImportHelpers.h"
#include "Utils/PVAttributes.h"
#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"
#include "HAL/IConsoleManager.h"
#include "Math/Box.h"
#include "ProceduralVegetationModule.h"

namespace PV::MeshSkinning
{
	namespace
	{
		constexpr float MinScale = 0.01f;

		// Largest RadialDistNorm (bind-time distance from the medial axis, in bind radii) that can still describe a
		// vertex on the imported tube surface (~1 plus bark relief); beyond it, no skeleton point was near it at bind time.
		constexpr float MaxPlausibleRadialNorm = 4.0f;

		// Diagnostics for the retained-mesh deformation; enable with pv.Skinning.Diagnostics 1, then re-execute the
		// Mesh Builder. Reports frozen vertices, bind-to-current BudNumber drift (re-issued/colliding buds) and outliers.
		static int32 GPVSkinningDiagnostics = 0;
		static FAutoConsoleVariableRef CVarPVSkinningDiagnostics(
			TEXT("pv.Skinning.Diagnostics"),
			GPVSkinningDiagnostics,
			TEXT("Log a per-run summary of DeformVertices: frozen vertices, collapsed influence weights, and bind-to-current BudNumber drift."),
			ECVF_Default);

		// An influence is reported when its current point has moved further from its bind position than this multiple of
		// its own bind radius; ordinary growth/bending stays well under it, a re-issued or colliding BudNumber does not.
		constexpr float DriftReportFactor = 25.0f;

		// Below this fraction of the thickest point on its own branch, a bind scale is a degenerate tapered-tip estimate
		// whose baked RadialDistNorm (RadialDist / near-zero bind scale) is hugely inflated - see ComputeEffectiveRadialScale.
		constexpr float DegenerateTipScaleFraction = 0.1f;

		// Average of the incoming and outgoing segment directions (degenerate-guarded). Mirrors the mesh builder.
		FVector3f ComputeTangent(const TArray<int32>& BranchPoints, int32 BranchPointIndex, const PV::FPointPositionAttributeConstView& Positions)
		{
			const int32 PointIndex = BranchPoints[BranchPointIndex];
			const FVector3f Position = Positions[PointIndex];

			FVector3f DirPrev = FVector3f::ZeroVector;
			FVector3f DirNext = FVector3f::ZeroVector;
			if (BranchPointIndex > 0 && Positions.IsValidIndex(BranchPoints[BranchPointIndex - 1]))
			{
				DirPrev = (Position - Positions[BranchPoints[BranchPointIndex - 1]]).GetSafeNormal();
			}
			if (BranchPoints.IsValidIndex(BranchPointIndex + 1) && Positions.IsValidIndex(BranchPoints[BranchPointIndex + 1]))
			{
				DirNext = (Positions[BranchPoints[BranchPointIndex + 1]] - Position).GetSafeNormal();
			}

			FVector3f Tangent = DirPrev + DirNext;
			if (Tangent.IsNearlyZero())
			{
				Tangent = DirNext.IsNearlyZero() ? DirPrev : DirNext;
			}
			Tangent = Tangent.GetSafeNormal();
			if (Tangent.IsNearlyZero())
			{
				Tangent = FVector3f::ForwardVector;
			}
			return Tangent;
		}

		// Fused-root handling for split topology: a non-trunk branch's index 0 never reads point 0's raw scale (it belongs
		// to the parent), extrapolating from the first owned points instead. Mirrors PVAttributesHelper::GetBranchPointScale.
		float ComputeScale(const TArray<int32>& BranchPoints, int32 BranchPointIndex, bool bTrunk, const PV::FPointScaleAttributeConstView& Scales)
		{
			if (BranchPointIndex == 0 && !bTrunk && BranchPoints.IsValidIndex(1) && Scales.IsValidIndex(BranchPoints[1]))
			{
				const float FirstOwnedScale = Scales[BranchPoints[1]];
				const float Elongation = (BranchPoints.IsValidIndex(2) && Scales.IsValidIndex(BranchPoints[2]))
					? (FirstOwnedScale - Scales[BranchPoints[2]]) : 0.0f;
				float NewScale = FirstOwnedScale + Elongation / UE_PI;
				if (NewScale <= 0.0f)
				{
					NewScale = FirstOwnedScale;
				}
				return NewScale;
			}
			const int32 PointIndex = BranchPoints[BranchPointIndex];
			return Scales.IsValidIndex(PointIndex) ? Scales[PointIndex] : 0.0f;
		}

		// Rows are (Tangent, Up, Binormal): TransformVector maps local (T,U,B) coords -> world.
		FMatrix44f MakeBasis(const FSkeletonFrame& Frame)
		{
			return FMatrix44f(Frame.Tangent, Frame.Up, Frame.Binormal, FVector3f::ZeroVector);
		}
	}

	void ComputeBranchMaxBindScale(const TArray<FSkeletonFrame>& BindFrames, TMap<int32, float>& OutBranchMaxBindScale)
	{
		OutBranchMaxBindScale.Reset();
		for (const FSkeletonFrame& BindFrame : BindFrames)
		{
			if (BindFrame.bValid)
			{
				float& MaxScale = OutBranchMaxBindScale.FindOrAdd(BindFrame.BranchIndex);
				MaxScale = FMath::Max(MaxScale, BindFrame.Scale);
			}
		}
	}

	float ComputeEffectiveRadialScale(const FSkeletonFrame& BindFrame, float CurrentScale, const TMap<int32, float>& BranchMaxBindScale, bool* bOutFrozenTip)
	{
		const float BranchMax = BranchMaxBindScale.FindRef(BindFrame.BranchIndex);
		const bool bDegenerateTip = BranchMax > MinScale && BindFrame.Scale < DegenerateTipScaleFraction * BranchMax;
		if (bOutFrozenTip)
		{
			*bOutFrozenTip = bDegenerateTip;
		}
		if (bDegenerateTip)
		{
			// RadialDistNorm was baked as RadialDist / max(bind scale, MinScale); multiplying it back by
			// that same clamped bind scale reproduces the original imported radial distance exactly.
			return FMath::Max(BindFrame.Scale, MinScale);
		}
		return CurrentScale;
	}

	void ComputeSkeletonFrames(
		const FManagedArrayCollection& Skeleton,
		TArray<FSkeletonFrame>& OutFrames,
		TMap<int32, int32>& OutBudNumberToPointIndex,
		const TArray<FSkeletonFrame>* ReferenceFrames,
		const TMap<int32, int32>* BudNumberToReferenceFrame)
	{
		OutFrames.Reset();
		OutBudNumberToPointIndex.Reset();

		const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(Skeleton);
		const PV::FBranchParentNumberAttributeConstView BranchParentNumber = PV::FBranchParentNumberAttribute::FindAttribute(Skeleton);
		const PV::FBranchHierarchyNumberAttributeConstView BranchHierarchy = PV::FBranchHierarchyNumberAttribute::FindAttribute(Skeleton);
		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(Skeleton);
		const PV::FPointScaleAttributeConstView Scales = PV::FPointScaleAttribute::FindAttribute(Skeleton);
		const PV::FPointBudNumberAttributeConstView BudNumbers = PV::FPointBudNumberAttribute::FindAttribute(Skeleton);

		if (!BranchPoints || !Positions || !Scales || !BudNumbers)
		{
			return;
		}

		const int32 NumPoints = Positions.Num();
		OutFrames.SetNum(NumPoints);
		TArray<bool> Assigned;
		Assigned.Init(false, NumPoints);

		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			// INDEX_NONE is the "no bud" sentinel, not an address: registering it collides every bud-less point on one
			// key, so a lookup resolves to whichever was added last rather than missing. Callers read a miss as "that
			// influence is gone" and renormalize over the survivors, which is the truthful answer for a bud-less point.
			if (BudNumbers[PointIndex] != INDEX_NONE)
			{
				OutBudNumberToPointIndex.Add(BudNumbers[PointIndex], PointIndex);
			}
		}

		const int32 NumBranches = BranchPoints.Num();
		TArray<int32> BranchOrder;
		BranchOrder.Reserve(NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			BranchOrder.Add(BranchIndex);
		}
		if (BranchHierarchy)
		{
			BranchOrder.Sort([&BranchHierarchy](int32 LeftBranchIndex, int32 RightBranchIndex) { return BranchHierarchy[LeftBranchIndex] < BranchHierarchy[RightBranchIndex]; });
		}

		for (int32 BranchIndex : BranchOrder)
		{
			const TArray<int32>& BranchPointIndices = BranchPoints[BranchIndex];
			const bool bTrunk = !BranchParentNumber || BranchParentNumber[BranchIndex] == 0;

			bool bHavePrev = false;
			FVector3f PrevTangent = FVector3f::ZeroVector;
			FVector3f PrevUp = FVector3f::ZeroVector;

			for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPointIndices.Num(); ++BranchPointIndex)
			{
				const int32 PointIndex = BranchPointIndices[BranchPointIndex];
				if (!Positions.IsValidIndex(PointIndex))
				{
					continue;
				}

				const FVector3f Tangent = ComputeTangent(BranchPointIndices, BranchPointIndex, Positions);
				const int32 BudNumber = BudNumbers.IsValidIndex(PointIndex) ? BudNumbers[PointIndex] : INDEX_NONE;

				// Anchor Up to the matching reference (bind-pose) frame, rotated rigidly onto this tangent, so edits
				// never spin the cross-section; points with no reference (newly grown, or bind time) parallel-transport.
				const int32* RefFrameIndex = (ReferenceFrames && BudNumberToReferenceFrame && BudNumber != INDEX_NONE)
					? BudNumberToReferenceFrame->Find(BudNumber) : nullptr;

				FVector3f Up;
				if (RefFrameIndex && ReferenceFrames->IsValidIndex(*RefFrameIndex) && (*ReferenceFrames)[*RefFrameIndex].bValid)
				{
					const FSkeletonFrame& Ref = (*ReferenceFrames)[*RefFrameIndex];
					const FQuat4f Rotation = FQuat4f::FindBetweenNormals(Ref.Tangent, Tangent);
					Up = Rotation.RotateVector(Ref.Up);
				}
				else if (!bHavePrev)
				{
					// Parallel-transport the up vector along the branch for reproducible torsion.
					FVector3f AxisA, AxisB;
					Tangent.FindBestAxisVectors(AxisA, AxisB);
					Up = AxisA;
				}
				else
				{
					const FQuat4f Rotation = FQuat4f::FindBetweenNormals(PrevTangent, Tangent);
					Up = Rotation.RotateVector(PrevUp);
				}
				Up = (Up - FVector3f::DotProduct(Up, Tangent) * Tangent).GetSafeNormal();
				if (Up.IsNearlyZero())
				{
					FVector3f AxisA, AxisB;
					Tangent.FindBestAxisVectors(AxisA, AxisB);
					Up = AxisA;
				}
				PrevTangent = Tangent;
				PrevUp = Up;
				bHavePrev = true;

				const bool bFusedRoot = (BranchPointIndex == 0 && !bTrunk);
				if (bFusedRoot && Assigned[PointIndex])
				{
					// Shared junction point: the parent branch owns its frame, so seed THIS child's transport chain from
					// the parent rather than an arbitrary axis - crotch vertices then blend both branches without collapsing.
					if (OutFrames[PointIndex].bValid)
					{
						PrevTangent = OutFrames[PointIndex].Tangent;
						PrevUp = OutFrames[PointIndex].Up;
						bHavePrev = true;
					}
					continue;
				}

				FSkeletonFrame& Frame = OutFrames[PointIndex];
				Frame.BudNumber = BudNumber;
				Frame.Position = Positions[PointIndex];
				Frame.Scale = ComputeScale(BranchPointIndices, BranchPointIndex, bTrunk, Scales);
				Frame.Tangent = Tangent;
				Frame.Up = Up;
				Frame.Binormal = FVector3f::CrossProduct(Tangent, Up).GetSafeNormal();
				Frame.BranchIndex = BranchIndex;
				Frame.BranchPointIndex = BranchPointIndex;
				Frame.bValid = true;
				Assigned[PointIndex] = true;
			}
		}
	}

	void WriteBindPose(const TArray<FSkeletonFrame>& Frames, FManagedArrayCollection& OutMeshData)
	{
		// ComputeSkeletonFrames leaves a hole for every skeleton point it never framed, and bValid is not part of the
		// persisted schema - so an unframed frame would read back as a valid-looking phantom carrying a zeroed pose and
		// an INDEX_NONE bud/branch. Drop them here rather than teaching every reader to recognise them.
		int32 NumValidFrames = 0;
		for (const FSkeletonFrame& Frame : Frames)
		{
			NumValidFrames += Frame.bValid ? 1 : 0;
		}
		if (NumValidFrames == 0)
		{
			return;
		}

		const int32 Base = OutMeshData.AddElements(NumValidFrames, PV::GroupNames::BindPoseGroup);

		PV::FBindPoseBudNumberAttributeView BudNumbers = PV::FBindPoseBudNumberAttribute::AddAttribute(OutMeshData);
		PV::FBindPosePositionAttributeView Positions = PV::FBindPosePositionAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseScaleAttributeView Scales = PV::FBindPoseScaleAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseTangentAttributeView Tangents = PV::FBindPoseTangentAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseUpAttributeView Ups = PV::FBindPoseUpAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseBinormalAttributeView Binormals = PV::FBindPoseBinormalAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseBranchIndexAttributeView BranchIndices = PV::FBindPoseBranchIndexAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseBranchPointIndexAttributeView BranchPointIndices = PV::FBindPoseBranchPointIndexAttribute::AddAttribute(OutMeshData);
		PV::FBindPoseIsGraftAttributeView IsGraftFlags = PV::FBindPoseIsGraftAttribute::AddAttribute(OutMeshData);

		int32 DestIndex = Base;
		for (const FSkeletonFrame& Frame : Frames)
		{
			if (!Frame.bValid)
			{
				continue;
			}
			BudNumbers[DestIndex] = Frame.BudNumber;
			Positions[DestIndex] = Frame.Position;
			Scales[DestIndex] = Frame.Scale;
			Tangents[DestIndex] = Frame.Tangent;
			Ups[DestIndex] = Frame.Up;
			Binormals[DestIndex] = Frame.Binormal;
			BranchIndices[DestIndex] = Frame.BranchIndex;
			BranchPointIndices[DestIndex] = Frame.BranchPointIndex;
			IsGraftFlags[DestIndex] = Frame.bIsGraft ? 1 : 0;
			++DestIndex;
		}
	}

	bool ReadBindPose(
		const FManagedArrayCollection& MeshData,
		TArray<FSkeletonFrame>& OutFrames,
		TMap<int32, int32>& OutBudNumberToFrameIndex)
	{
		OutFrames.Reset();
		OutBudNumberToFrameIndex.Reset();

		const PV::FBindPoseBudNumberAttributeConstView BudNumbers = PV::FBindPoseBudNumberAttribute::FindAttribute(MeshData);
		const PV::FBindPosePositionAttributeConstView Positions = PV::FBindPosePositionAttribute::FindAttribute(MeshData);
		const PV::FBindPoseScaleAttributeConstView Scales = PV::FBindPoseScaleAttribute::FindAttribute(MeshData);
		const PV::FBindPoseTangentAttributeConstView Tangents = PV::FBindPoseTangentAttribute::FindAttribute(MeshData);
		const PV::FBindPoseUpAttributeConstView Ups = PV::FBindPoseUpAttribute::FindAttribute(MeshData);
		const PV::FBindPoseBinormalAttributeConstView Binormals = PV::FBindPoseBinormalAttribute::FindAttribute(MeshData);
		// These two must be restored, or every frame keeps FSkeletonFrame's INDEX_NONE and ComputeBranchMaxBindScale
		// collapses to one global bucket (the trunk max), misreading most of the canopy as a degenerate tapered tip.
		const PV::FBindPoseBranchIndexAttributeConstView BranchIndices = PV::FBindPoseBranchIndexAttribute::FindAttribute(MeshData);
		const PV::FBindPoseBranchPointIndexAttributeConstView BranchPointIndices = PV::FBindPoseBranchPointIndexAttribute::FindAttribute(MeshData);
		// Optional (payloads predating the graft-provenance flag lack it): absent => bIsGraft false, the pre-flag behaviour.
		const PV::FBindPoseIsGraftAttributeConstView IsGraftFlags = PV::FBindPoseIsGraftAttribute::FindAttribute(MeshData);

		if (!BudNumbers || !Positions || !Scales || !Tangents || !Ups || !Binormals)
		{
			return false;
		}

		const int32 NumFrames = BudNumbers.Num();
		OutFrames.SetNum(NumFrames);
		for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
		{
			FSkeletonFrame& Frame = OutFrames[FrameIndex];
			Frame.BudNumber = BudNumbers[FrameIndex];
			Frame.Position = Positions[FrameIndex];
			Frame.Scale = Scales[FrameIndex];
			Frame.Tangent = Tangents[FrameIndex];
			Frame.Up = Ups[FrameIndex];
			Frame.Binormal = Binormals[FrameIndex];
			Frame.BranchIndex = (BranchIndices && BranchIndices.IsValidIndex(FrameIndex)) ? BranchIndices[FrameIndex] : INDEX_NONE;
			Frame.BranchPointIndex = (BranchPointIndices && BranchPointIndices.IsValidIndex(FrameIndex)) ? BranchPointIndices[FrameIndex] : INDEX_NONE;
			Frame.bIsGraft = (IsGraftFlags && IsGraftFlags.IsValidIndex(FrameIndex)) ? (IsGraftFlags[FrameIndex] != 0) : false;
			// Payloads written before WriteBindPose dropped unframed points still carry phantom entries. Every consumer
			// reaches a frame by bud number, so INDEX_NONE - FSkeletonFrame's "no bud" sentinel - marks one: it is
			// unreachable by any legitimate lookup, and registering it would collide all such entries on one key.
			Frame.bValid = (Frame.BudNumber != INDEX_NONE);
			if (Frame.bValid)
			{
				OutBudNumberToFrameIndex.Add(Frame.BudNumber, FrameIndex);
			}
		}
		return true;
	}

	void BindVertices(
		const FManagedArrayCollection& Skeleton,
		const TArray<FSkeletonFrame>& Frames,
		const TArray<FVector3f>& VertexPositions,
		FManagedArrayCollection& OutMeshData)
	{
		const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(Skeleton);
		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(Skeleton);
		if (!BranchPoints || !Positions)
		{
			return;
		}

		const int32 NumPoints = Positions.Num();
		TArray<FVector3f> PointPositions;
		PointPositions.SetNum(NumPoints);
		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			PointPositions[PointIndex] = Positions[PointIndex];
		}

		const int32 NumBranches = BranchPoints.Num();
		const int32 NumVertices = VertexPositions.Num();

		// Precompute each branch's topologically-eligible neighbourhood once (self + immediate children + parent +
		// parent's other children), so the crotch blend below can never cross onto a spatially-close but unrelated branch.
		const PV::Facades::FBranchFacade BranchFacade(Skeleton);
		const TManagedArray<int32>& BranchNumbers = BranchFacade.GetBranchNumbers();

		// One-time BranchNumber -> BranchIndex lookup, so every resolution below is O(1) instead of a linear Find.
		TMap<int32, int32> BranchNumberToIndex;
		BranchNumberToIndex.Reserve(NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			BranchNumberToIndex.Add(BranchNumbers[BranchIndex], BranchIndex);
		}

		// Child adjacency and parent links kept as INDICES, built from GetParentBranchNumber (one O(1) read per branch).
		// GetImmediateChildren is avoided: it re-derives the same relation per child via its own Find plus a re-check.
		TArray<TArray<int32>> ImmediateChildIndicesByBranch;
		ImmediateChildIndicesByBranch.SetNum(NumBranches);
		TArray<int32> ParentIndexByBranch;
		ParentIndexByBranch.Init(INDEX_NONE, NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			const int32 ParentBranchNumber = BranchFacade.GetParentBranchNumber(BranchIndex);
			if (const int32* ParentIndex = BranchNumberToIndex.Find(ParentBranchNumber))
			{
				ParentIndexByBranch[BranchIndex] = *ParentIndex;
				ImmediateChildIndicesByBranch[*ParentIndex].Add(BranchIndex);
			}
		}

		// Depth from the root per branch (root = 0), memoized up the parent chain so the whole tree costs O(NumBranches).
		// Used only to break near-ties in the owner test below, where "shallower" means the wall that was already there.
		TArray<int32> DepthByBranch;
		DepthByBranch.Init(INDEX_NONE, NumBranches);
		{
			TArray<int32, TInlineAllocator<32>> Chain;
			for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
			{
				Chain.Reset();
				int32 Current = BranchIndex;
				while (Current != INDEX_NONE && DepthByBranch[Current] == INDEX_NONE && Chain.Num() <= NumBranches)
				{
					Chain.Add(Current);
					Current = ParentIndexByBranch[Current];
				}
				// -1 when the walk ran off the root (or bailed out of a malformed parent cycle), so the first branch lands on 0.
				int32 Depth = (Current != INDEX_NONE && DepthByBranch[Current] != INDEX_NONE) ? DepthByBranch[Current] : -1;
				for (int32 ChainIndex = Chain.Num() - 1; ChainIndex >= 0; --ChainIndex)
				{
					DepthByBranch[Chain[ChainIndex]] = ++Depth;
				}
			}
		}

		auto AddImmediateChildIndices = [&ImmediateChildIndicesByBranch](int32 BranchIndex, TSet<int32>& OutEligible)
		{
			for (int32 ChildIndex : ImmediateChildIndicesByBranch[BranchIndex])
			{
				OutEligible.Add(ChildIndex);
			}
		};

		TArray<TArray<int32>> EligibleBranchesByBranch;
		EligibleBranchesByBranch.SetNum(NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			TSet<int32> Eligible;
			Eligible.Add(BranchIndex);
			AddImmediateChildIndices(BranchIndex, Eligible);

			const int32 ParentIndex = ParentIndexByBranch[BranchIndex];
			if (ParentIndex != INDEX_NONE)
			{
				Eligible.Add(ParentIndex);
				AddImmediateChildIndices(ParentIndex, Eligible);
			}

			EligibleBranchesByBranch[BranchIndex] = Eligible.Array();
		}

		// Broadphase for the nearest-branch sweep below. A branch's points bound every segment DistToBranch can pick, and
		// its thickest point bounds the radius that normalizes the result, so BoundsDistSq / MaxLocalScaleSq is a true
		// lower bound on that branch's normalized distance - cheap enough to reject nearly every branch per vertex.
		TArray<FBox3f> BranchBounds;
		BranchBounds.Init(FBox3f(ForceInit), NumBranches);
		TArray<float> BranchMaxLocalScaleSq;
		BranchMaxLocalScaleSq.Init(MinScale * MinScale, NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			float MaxLocalScale = MinScale;
			for (int32 PointIndex : BranchPoints[BranchIndex])
			{
				if (!PointPositions.IsValidIndex(PointIndex))
				{
					continue;
				}
				BranchBounds[BranchIndex] += PointPositions[PointIndex];
				if (Frames.IsValidIndex(PointIndex) && Frames[PointIndex].bValid)
				{
					MaxLocalScale = FMath::Max(MaxLocalScale, Frames[PointIndex].Scale);
				}
			}
			BranchMaxLocalScaleSq[BranchIndex] = MaxLocalScale * MaxLocalScale;
		}

		// Distance to one branch's polyline in local radii; Max() means the branch has no usable segment.
		auto MeasureBranchDistSq = [&BranchPoints, &PointPositions, &Frames](int32 BranchIndex, const FVector3f& VertexPosition) -> float
		{
			const TArray<int32>& BranchPointIndices = BranchPoints[BranchIndex];
			if (BranchPointIndices.Num() < 2)
			{
				return TNumericLimits<float>::Max();
			}
			FVector3f Closest;
			float DistSq = TNumericLimits<float>::Max();
			int32 PointIndex = INDEX_NONE;
			PV::ImportHelper::DistToBranch(VertexPosition, PointPositions, BranchPointIndices, Closest, DistSq, PointIndex);
			if (PointIndex == INDEX_NONE)
			{
				return TNumericLimits<float>::Max();
			}
			const float LocalScale = Frames.IsValidIndex(PointIndex) && Frames[PointIndex].bValid
				? FMath::Max(Frames[PointIndex].Scale, MinScale)
				: MinScale;
			return DistSq / (LocalScale * LocalScale);
		};

		PV::FBindBudNumbersAttributeView BindBudNumbers = PV::FBindBudNumbersAttribute::AddAttribute(OutMeshData);
		PV::FBindWeightsAttributeView BindWeights = PV::FBindWeightsAttribute::AddAttribute(OutMeshData);
		PV::FBindAlongTangentAttributeView BindAlongTangents = PV::FBindAlongTangentAttribute::AddAttribute(OutMeshData);
		PV::FBindRadialLocalAttributeView BindRadialLocals = PV::FBindRadialLocalAttribute::AddAttribute(OutMeshData);
		PV::FBindRadialDistNormAttributeView BindRadialDistNorms = PV::FBindRadialDistNormAttribute::AddAttribute(OutMeshData);

		// Scratch reused across all vertices: BestDistSqByPoint is sized once and only the entries touched for the
		// current vertex are written or reset, so a slot reading Max() unambiguously means "not touched yet this vertex".
		TArray<float> BestDistSqByPoint;
		BestDistSqByPoint.Init(TNumericLimits<float>::Max(), NumPoints);
		TArray<int32> TouchedPoints;
		// Same touched-slot discipline as BestDistSqByPoint: sized once, and only the branches actually measured for the
		// current vertex are written and reset, so Max() always means "not measured for this vertex".
		TArray<float> BranchDistSq;
		BranchDistSq.Init(TNumericLimits<float>::Max(), NumBranches);
		TArray<int32> TouchedBranches;
		TArray<TPair<int32, float>> Candidates;
		// Parallel to BestDistSqByPoint, reset through the same TouchedPoints list: 1 while the point belongs to the branch
		// owning the CURRENT vertex. The flattened, sorted candidate pool loses that, and the reservation below needs it.
		TArray<uint8> OwnerPointFlag;
		OwnerPointFlag.Init(0, NumPoints);

		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			const FVector3f VertexPosition = VertexPositions[VertexIndex];

			// Branch distance is normalized by local radius, so a vertex on a thick branch isn't stolen by a nominally
			// closer thin one. Only TOPOLOGICALLY eligible branches may blend a crotch vertex - their frames are twist-consistent.
			constexpr float CrotchDistFactorSq = 1.5f * 1.5f;
			int32 NearestBranch = INDEX_NONE;
			float NearestBranchDistSq = TNumericLimits<float>::Max();
			TouchedBranches.Reset();
			for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
			{
				if (!BranchBounds[BranchIndex].IsValid)
				{
					continue;
				}
				// The exact distance can only exceed the bound, so a branch already no closer than the incumbent can
				// never win the strict comparison below - skipping it leaves the winner and the tie-break order intact.
				// The slack keeps that guarantee ahead of the rounding in the bound's own division, at ~0.1% less culling.
				constexpr float BroadphaseBoundSlack = 0.999f;
				const float LowerBoundDistSq = BranchBounds[BranchIndex].ComputeSquaredDistanceToPoint(VertexPosition) / BranchMaxLocalScaleSq[BranchIndex];
				if (LowerBoundDistSq * BroadphaseBoundSlack >= NearestBranchDistSq)
				{
					continue;
				}
				const float NormDistSq = MeasureBranchDistSq(BranchIndex, VertexPosition);
				if (NormDistSq == TNumericLimits<float>::Max())
				{
					continue;
				}
				BranchDistSq[BranchIndex] = NormDistSq;
				TouchedBranches.Add(BranchIndex);
				if (NormDistSq < NearestBranchDistSq)
				{
					NearestBranchDistSq = NormDistSq;
					NearestBranch = BranchIndex;
				}
			}

			TouchedPoints.Reset();
			if (NearestBranch != INDEX_NONE)
			{
				// The eligibility and owner tests need exact distances across this whole neighbourhood, and the
				// broadphase is free to have skipped any of it once the winner was already tighter.
				for (int32 CandidateBranchIndex : EligibleBranchesByBranch[NearestBranch])
				{
					if (BranchDistSq[CandidateBranchIndex] != TNumericLimits<float>::Max())
					{
						continue;
					}
					const float NormDistSq = MeasureBranchDistSq(CandidateBranchIndex, VertexPosition);
					if (NormDistSq == TNumericLimits<float>::Max())
					{
						continue;
					}
					BranchDistSq[CandidateBranchIndex] = NormDistSq;
					TouchedBranches.Add(CandidateBranchIndex);
				}

				const float EligibleDistSq = NearestBranchDistSq * CrotchDistFactorSq;

				// NearestBranch cannot decide ownership: distance in local radii is ~1 on ANY hull, so its minimum picks the
				// branch the vertex is furthest INSIDE. Score the residual |dist-1| and break near-ties toward the parent wall.
				constexpr float OwnerResidualTieBand = 0.15f;
				float BestOwnerResidual = TNumericLimits<float>::Max();
				for (int32 CandidateBranchIndex : EligibleBranchesByBranch[NearestBranch])
				{
					if (BranchDistSq[CandidateBranchIndex] <= EligibleDistSq)
					{
						BestOwnerResidual = FMath::Min(BestOwnerResidual, FMath::Abs(FMath::Sqrt(BranchDistSq[CandidateBranchIndex]) - 1.0f));
					}
				}
				// Two passes rather than one so the winner does not depend on iteration order: the band is measured
				// against the best residual overall, not against whatever was seen first.
				int32 OwnerBranch = NearestBranch;
				int32 OwnerDepth = TNumericLimits<int32>::Max();
				float OwnerResidual = TNumericLimits<float>::Max();
				for (int32 CandidateBranchIndex : EligibleBranchesByBranch[NearestBranch])
				{
					if (BranchDistSq[CandidateBranchIndex] > EligibleDistSq)
					{
						continue;
					}
					const float Residual = FMath::Abs(FMath::Sqrt(BranchDistSq[CandidateBranchIndex]) - 1.0f);
					if (Residual > BestOwnerResidual + OwnerResidualTieBand)
					{
						continue;
					}
					if (DepthByBranch[CandidateBranchIndex] < OwnerDepth || (DepthByBranch[CandidateBranchIndex] == OwnerDepth && Residual < OwnerResidual))
					{
						OwnerBranch = CandidateBranchIndex;
						OwnerDepth = DepthByBranch[CandidateBranchIndex];
						OwnerResidual = Residual;
					}
				}

				for (int32 CandidateBranchIndex : EligibleBranchesByBranch[NearestBranch])
				{
					if (BranchDistSq[CandidateBranchIndex] > EligibleDistSq)
					{
						continue;
					}
					const bool bOwningBranch = (CandidateBranchIndex == OwnerBranch);
					for (int32 PointIndex : BranchPoints[CandidateBranchIndex])
					{
						if (Frames.IsValidIndex(PointIndex) && Frames[PointIndex].bValid && PointPositions.IsValidIndex(PointIndex))
						{
							const float DistSq = FVector3f::DistSquared(VertexPosition, PointPositions[PointIndex]);
							float& Slot = BestDistSqByPoint[PointIndex];
							if (Slot == TNumericLimits<float>::Max())
							{
								TouchedPoints.Add(PointIndex);
							}
							Slot = FMath::Min(Slot, DistSq);
							// A fused root point is listed by both parent and child, so OR rather than assign - the
							// branch visited last must not be able to clear the flag.
							OwnerPointFlag[PointIndex] |= bOwningBranch ? 1 : 0;
						}
					}
				}
			}

			// BranchDistSq is done for this vertex; clear exactly the slots measured for it.
			for (int32 BranchIndex : TouchedBranches)
			{
				BranchDistSq[BranchIndex] = TNumericLimits<float>::Max();
			}

			Candidates.Reset();
			Candidates.Reserve(TouchedPoints.Num());
			for (int32 PointIndex : TouchedPoints)
			{
				Candidates.Add(TPair<int32, float>(PointIndex, BestDistSqByPoint[PointIndex]));
				BestDistSqByPoint[PointIndex] = TNumericLimits<float>::Max();
			}
			Candidates.Sort([](const TPair<int32, float>& Left, const TPair<int32, float>& Right) { return Left.Value < Right.Value; });

			TArray<int32> OutBuds;
			TArray<float> OutWeights;
			TArray<float> OutAlong;
			TArray<FVector2f> OutRadialLocal;
			TArray<float> OutRadialDistNorm;

			// Branch-level eligibility only vouches for a branch's CLOSEST point, so a far-off thick-trunk point can still
			// outrank the true nearby point on a thin branch, and its lever arm explodes once growth rotates that frame.
			constexpr float MaxPointDistScaleFactor = 8.0f;

			// Ranking points by RAW distance throws away the owner test - a finely sampled child takes every slot on a
			// parent-wall vertex - so reserve owner slots and floor the owner's share above MinSurvivingWeightFraction.
			constexpr int32 MinOwnerInfluences = MaxInfluences / 2;
			// Must stay above PVMeshBuilder's MinSurvivingWeightFraction; the margin absorbs the float division there.
			constexpr float MinOwnerWeightShare = 0.6f;

			float WeightSum = 0.0f;
			TArray<int32, TInlineAllocator<MinOwnerInfluences>> ReservedCandidates;
			TArray<uint8, TInlineAllocator<MaxInfluences>> OutIsOwner;

			auto TryAddCandidate = [&](int32 CandidateIndex) -> bool
			{
				const int32 PointIndex = Candidates[CandidateIndex].Key;
				const FSkeletonFrame& Frame = Frames[PointIndex];

				const float Dist = FMath::Sqrt(FMath::Max(Candidates[CandidateIndex].Value, 0.0f));
				const float LocalScale = FMath::Max(Frame.Scale, MinScale);
				if (Dist > MaxPointDistScaleFactor * LocalScale)
				{
					return false;
				}

				const FVector3f Delta = VertexPosition - Frame.Position;
				const float Along = FVector3f::DotProduct(Delta, Frame.Tangent);
				const FVector3f RadialVec = Delta - Along * Frame.Tangent;
				const float RadialDist = RadialVec.Size();
				const FVector3f RadialDir = RadialDist > UE_KINDA_SMALL_NUMBER ? (RadialVec / RadialDist) : FVector3f::ZeroVector;
				const FVector2f RadialLocal(FVector3f::DotProduct(RadialDir, Frame.Up), FVector3f::DotProduct(RadialDir, Frame.Binormal));
				const float RadialDistNorm = RadialDist / LocalScale;

				const float Weight = 1.0f / (Dist + UE_KINDA_SMALL_NUMBER);

				OutBuds.Add(Frame.BudNumber);
				OutWeights.Add(Weight);
				OutIsOwner.Add(OwnerPointFlag[PointIndex]);
				OutAlong.Add(Along);
				OutRadialLocal.Add(RadialLocal);
				OutRadialDistNorm.Add(RadialDistNorm);
				WeightSum += Weight;
				return true;
			};

			for (int32 CandidateIndex = 0; CandidateIndex < Candidates.Num() && ReservedCandidates.Num() < MinOwnerInfluences; ++CandidateIndex)
			{
				if (OwnerPointFlag[Candidates[CandidateIndex].Key] && TryAddCandidate(CandidateIndex))
				{
					ReservedCandidates.Add(CandidateIndex);
				}
			}
			for (int32 CandidateIndex = 0; CandidateIndex < Candidates.Num() && OutBuds.Num() < MaxInfluences; ++CandidateIndex)
			{
				if (!ReservedCandidates.Contains(CandidateIndex))
				{
					TryAddCandidate(CandidateIndex);
				}
			}

			// OutIsOwner is parallel to OutWeights, so the floor also accounts for owner points the general pass picked up.
			{
				float OwnerWeight = 0.0f;
				float OtherWeight = 0.0f;
				for (int32 InfluenceIndex = 0; InfluenceIndex < OutIsOwner.Num(); ++InfluenceIndex)
				{
					if (OutIsOwner[InfluenceIndex])
					{
						OwnerWeight += OutWeights[InfluenceIndex];
					}
					else
					{
						OtherWeight += OutWeights[InfluenceIndex];
					}
				}

				if (OwnerWeight > UE_KINDA_SMALL_NUMBER && OtherWeight > UE_KINDA_SMALL_NUMBER
					&& OwnerWeight < MinOwnerWeightShare * (OwnerWeight + OtherWeight))
				{
					// Shrink the non-owner side rather than inflating the owner, so every owner weight - and the owner's
					// internal distance ordering and magnitudes - stays exactly as measured.
					const float TargetOtherWeight = OwnerWeight * (1.0f - MinOwnerWeightShare) / MinOwnerWeightShare;
					const float Rescale = TargetOtherWeight / OtherWeight;
					for (int32 InfluenceIndex = 0; InfluenceIndex < OutIsOwner.Num(); ++InfluenceIndex)
					{
						if (!OutIsOwner[InfluenceIndex])
						{
							OutWeights[InfluenceIndex] *= Rescale;
						}
					}
					WeightSum = OwnerWeight + TargetOtherWeight;
				}
			}

			// Candidates holds exactly the touched points, so this clears every flag set for this vertex.
			for (const TPair<int32, float>& Candidate : Candidates)
			{
				OwnerPointFlag[Candidate.Key] = 0;
			}

			// Every candidate failed the plausibility check above: fall back to the raw-nearest one anyway so the vertex
			// still deforms with *something* rather than being silently dropped. Expected to be vanishingly rare.
			if (OutBuds.IsEmpty() && Candidates.Num() > 0)
			{
				const int32 PointIndex = Candidates[0].Key;
				const FSkeletonFrame& Frame = Frames[PointIndex];
				const float LocalScale = FMath::Max(Frame.Scale, MinScale);

				const FVector3f Delta = VertexPosition - Frame.Position;
				const float Along = FVector3f::DotProduct(Delta, Frame.Tangent);
				const FVector3f RadialVec = Delta - Along * Frame.Tangent;
				const float RadialDist = RadialVec.Size();
				const FVector3f RadialDir = RadialDist > UE_KINDA_SMALL_NUMBER ? (RadialVec / RadialDist) : FVector3f::ZeroVector;
				const FVector2f RadialLocal(FVector3f::DotProduct(RadialDir, Frame.Up), FVector3f::DotProduct(RadialDir, Frame.Binormal));
				const float RadialDistNorm = RadialDist / LocalScale;

				OutBuds.Add(Frame.BudNumber);
				OutWeights.Add(1.0f);
				OutAlong.Add(Along);
				OutRadialLocal.Add(RadialLocal);
				OutRadialDistNorm.Add(RadialDistNorm);
				WeightSum = 1.0f;
			}

			if (WeightSum > UE_KINDA_SMALL_NUMBER)
			{
				for (float& Weight : OutWeights)
				{
					Weight /= WeightSum;
				}
			}

			BindBudNumbers[VertexIndex] = MoveTemp(OutBuds);
			BindWeights[VertexIndex] = MoveTemp(OutWeights);
			BindAlongTangents[VertexIndex] = MoveTemp(OutAlong);
			BindRadialLocals[VertexIndex] = MoveTemp(OutRadialLocal);
			BindRadialDistNorms[VertexIndex] = MoveTemp(OutRadialDistNorm);
		}
	}

	bool DeformVertices(
		const FManagedArrayCollection& MeshData,
		const FManagedArrayCollection& CurrentSkeleton,
		TArray<FVector3f>& InOutPositions,
		TArray<FVector3f>& InOutNormals)
	{
		const PV::FBindBudNumbersAttributeConstView BindBudNumbers = PV::FBindBudNumbersAttribute::FindAttribute(MeshData);
		const PV::FBindWeightsAttributeConstView BindWeights = PV::FBindWeightsAttribute::FindAttribute(MeshData);
		const PV::FBindAlongTangentAttributeConstView BindAlongTangents = PV::FBindAlongTangentAttribute::FindAttribute(MeshData);
		const PV::FBindRadialLocalAttributeConstView BindRadialLocals = PV::FBindRadialLocalAttribute::FindAttribute(MeshData);
		const PV::FBindRadialDistNormAttributeConstView BindRadialDistNorms = PV::FBindRadialDistNormAttribute::FindAttribute(MeshData);

		if (!BindBudNumbers || !BindWeights || !BindAlongTangents || !BindRadialLocals || !BindRadialDistNorms)
		{
			return false;
		}

		// Without the bind pose every BudToBindFrame lookup below misses, which silently downgrades the deformation:
		// no degenerate-tip freeze, no implausible-radius correction and untransformed normals. Bail instead, so the
		// caller can tell "deformed against the bind pose" from "deformed against nothing".
		TArray<FSkeletonFrame> BindFrames;
		TMap<int32, int32> BudToBindFrame;
		if (!ReadBindPose(MeshData, BindFrames, BudToBindFrame))
		{
			return false;
		}

		// Anchor the current frames to the bind pose so each point's cross-section follows its own tangent change rigidly;
		// reseeding an arbitrary up vector spins the cross-section and pinches the mesh when an early point is edited.
		TArray<FSkeletonFrame> CurrentFrames;
		TMap<int32, int32> BudToCurrentPoint;
		ComputeSkeletonFrames(CurrentSkeleton, CurrentFrames, BudToCurrentPoint, &BindFrames, &BudToBindFrame);

		// Thickest bind-time scale per branch, to recognise degenerate tapered-tip points whose baked RadialDistNorm is
		// unreliable (see ComputeEffectiveRadialScale / DegenerateTipScaleFraction).
		TMap<int32, float> BranchMaxBindScale;
		ComputeBranchMaxBindScale(BindFrames, BranchMaxBindScale);

		const int32 NumVertices = InOutPositions.Num();
		const bool bHaveNormals = InOutNormals.Num() == NumVertices;

		const bool bDiagnostics = GPVSkinningDiagnostics != 0;
		int32 DiagNumNoInfluence = 0;   // no bind influence resolved at all -> left at imported position
		int32 DiagNumEmptyBinding = 0;  // ...because the vertex was bound to nothing at import
		int32 DiagNumBudMissing = 0;    // ...because every bound BudNumber vanished from the skeleton
		int32 DiagNumFrameInvalid = 0;  // ...because those points carry no frame (bValid == false)
		int32 DiagNumCollapsed = 0;     // influences resolved but the Align fade zeroed every weight
		int32 DiagNumDrifted = 0;       // vertices using at least one far-drifted influence
		float DiagMaxDrift = 0.0f;      // worst bind->current distance for a single influence
		int32 DiagWorstDriftBudNumber = INDEX_NONE;
		float DiagMaxDisplacement = 0.0f;
		int32 DiagNumSurvivors = 0;           // vertices the Mesh Builder's cull pass will keep
		int32 DiagNumSurvivorsDisplaced = 0;  // ...of those, how many moved implausibly far
		float DiagMaxDisplacementLive = 0.0f; // ...and the worst among them, in local radii

		// Displacement has to be judged in LOCAL RADII, not world units: the trunk here is ~15 units thick and the twigs
		// well under 1, so any absolute threshold is simultaneously far too loose for a twig and too tight for the trunk.
		constexpr float LargeDisplacementScaleFactor = 3.0f;

		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			if (!BindBudNumbers.IsValidIndex(VertexIndex))
			{
				continue;
			}

			const FVector3f ImportedPos = InOutPositions[VertexIndex];
			bool bVertexDrifted = false;

			const TArray<int32>& Buds = BindBudNumbers[VertexIndex];
			const TArray<float>& Weights = BindWeights[VertexIndex];
			const TArray<float>& AlongTangents = BindAlongTangents[VertexIndex];
			const TArray<FVector2f>& RadialLocals = BindRadialLocals[VertexIndex];
			const TArray<float>& RadialDistNorms = BindRadialDistNorms[VertexIndex];

			const int32 NumInfluences = Buds.Num();

			// Mirror of the Mesh Builder's cull test (PVMeshBuilder.cpp): only vertices keeping at least half their bind
			// weight reach the viewport, so displacement is measured separately for them. Keep in sync with the cull pass.
			bool bSurvivesCull = false;
			{
				constexpr float MinSurvivingWeightFraction = 0.5f;
				float CullLiveWeight = 0.0f;
				float CullTotalWeight = 0.0f;
				for (int32 InfluenceIndex = 0; InfluenceIndex < NumInfluences; ++InfluenceIndex)
				{
					const float Weight = Weights.IsValidIndex(InfluenceIndex) ? Weights[InfluenceIndex] : 0.0f;
					CullTotalWeight += Weight;
					if (BudToCurrentPoint.Find(Buds[InfluenceIndex]) != nullptr)
					{
						CullLiveWeight += Weight;
					}
				}
				bSurvivesCull = (CullTotalWeight > UE_SMALL_NUMBER) && ((CullLiveWeight / CullTotalWeight) >= MinSurvivingWeightFraction);
			}

			// Pass 1: top-2 DOMINANT influences, later blended by slerping the TANGENT and rotating the best frame's Up
			// rigidly - averaging the two Ups collapses them against the averaged tangent as a fused fork opens to 90 degrees.
			int32 BestCurrentIndex = INDEX_NONE;
			int32 BestInfluenceIndex = INDEX_NONE;
			int32 SecondCurrentIndex = INDEX_NONE;
			int32 SecondInfluenceIndex = INDEX_NONE;
			int32 DiagNumResolved = 0;   // influences whose BudNumber found a point in the current skeleton
			{
				float BestWeight = -1.0f;
				float SecondWeight = -1.0f;
				for (int32 InfluenceIndex = 0; InfluenceIndex < NumInfluences; ++InfluenceIndex)
				{
					const int32* CurrentPointIndex = BudToCurrentPoint.Find(Buds[InfluenceIndex]);
					if (!CurrentPointIndex || !CurrentFrames.IsValidIndex(*CurrentPointIndex))
					{
						continue;
					}
					++DiagNumResolved;
					if (!CurrentFrames[*CurrentPointIndex].bValid)
					{
						continue;
					}
					const float Weight = Weights.IsValidIndex(InfluenceIndex) ? Weights[InfluenceIndex] : 0.0f;
					if (Weight > BestWeight)
					{
						SecondWeight = BestWeight;
						SecondCurrentIndex = BestCurrentIndex;
						SecondInfluenceIndex = BestInfluenceIndex;
						BestWeight = Weight;
						BestCurrentIndex = *CurrentPointIndex;
						BestInfluenceIndex = InfluenceIndex;
					}
					else if (Weight > SecondWeight)
					{
						SecondWeight = Weight;
						SecondCurrentIndex = *CurrentPointIndex;
						SecondInfluenceIndex = InfluenceIndex;
					}
				}
			}
			if (BestCurrentIndex == INDEX_NONE)
			{
				// No surviving influence -> leave the vertex at its bind position (graceful). Split by cause: the fixes differ.
				++DiagNumNoInfluence;
				if (NumInfluences == 0)
				{
					++DiagNumEmptyBinding;   // BindVertices baked no influence for this vertex at import
				}
				else if (DiagNumResolved == 0)
				{
					++DiagNumBudMissing;     // every bound BudNumber is gone from the current skeleton
				}
				else
				{
					++DiagNumFrameInvalid;   // buds present, but ComputeSkeletonFrames never framed them
				}
				continue;
			}
			const FSkeletonFrame& BestFrame = CurrentFrames[BestCurrentIndex];

			FVector3f DominantTangent = BestFrame.Tangent;
			FVector3f DominantUp = BestFrame.Up;
			FVector3f DominantBinormal = BestFrame.Binormal;
			if (SecondCurrentIndex != INDEX_NONE)
			{
				const FSkeletonFrame& SecondFrame = CurrentFrames[SecondCurrentIndex];
				const float BestBlendWeight = Weights.IsValidIndex(BestInfluenceIndex) ? Weights[BestInfluenceIndex] : 0.0f;
				const float SecondBlendWeight = Weights.IsValidIndex(SecondInfluenceIndex) ? Weights[SecondInfluenceIndex] : 0.0f;
				const float BlendSum = BestBlendWeight + SecondBlendWeight;
				if (BlendSum > UE_KINDA_SMALL_NUMBER)
				{
					const float Alpha = SecondBlendWeight / BlendSum;
					DominantTangent = FVector3f::SlerpNormals(BestFrame.Tangent, SecondFrame.Tangent, Alpha);
					const FQuat4f Rotation = FQuat4f::FindBetweenNormals(BestFrame.Tangent, DominantTangent);
					DominantUp = Rotation.RotateVector(BestFrame.Up);
					DominantBinormal = FVector3f::CrossProduct(DominantTangent, DominantUp).GetSafeNormal();
				}
			}

			// Pass 2 blends only the on-axis point (webbing motion at a fork) and the radial MAGNITUDE (radius edits);
			// the cross-section BASIS is not blended here - it comes from the top-2 blend computed above.
			FVector3f AccumAxis = FVector3f::ZeroVector;
			float AccumRadialMag = 0.0f;
			float AccumWeight = 0.0f;
			FVector3f AccumNormal = FVector3f::ZeroVector;
			float AccumNormalWeight = 0.0f;

			for (int32 InfluenceIndex = 0; InfluenceIndex < NumInfluences; ++InfluenceIndex)
			{
				const int32 Bud = Buds[InfluenceIndex];
				const int32* CurrentPointIndex = BudToCurrentPoint.Find(Bud);
				if (!CurrentPointIndex || !CurrentFrames.IsValidIndex(*CurrentPointIndex))
				{
					// Removed skeleton point: drop this influence and renormalize over survivors.
					continue;
				}
				const FSkeletonFrame& CurrentFrame = CurrentFrames[*CurrentPointIndex];
				if (!CurrentFrame.bValid)
				{
					continue;
				}

				// Growth and bending move a point by a few multiples of its own radius; a jump far beyond that means this
				// BudNumber no longer denotes the same physical point (deleted and re-issued, or clobbered by a duplicate).
				if (bDiagnostics)
				{
					if (const int32* DiagBindFrameIndex = BudToBindFrame.Find(Bud))
					{
						if (BindFrames.IsValidIndex(*DiagBindFrameIndex))
						{
							const FSkeletonFrame& DiagBindFrame = BindFrames[*DiagBindFrameIndex];
							const float Drift = (CurrentFrame.Position - DiagBindFrame.Position).Size();
							if (Drift > DriftReportFactor * FMath::Max(DiagBindFrame.Scale, MinScale))
							{
								bVertexDrifted = true;
								if (Drift > DiagMaxDrift)
								{
									DiagMaxDrift = Drift;
									DiagWorstDriftBudNumber = Bud;
								}
							}
						}
					}
				}

				float Weight = Weights.IsValidIndex(InfluenceIndex) ? Weights[InfluenceIndex] : 0.0f;

				// Fade an influence as its tangent diverges from the dominant one, so a fused fork's parent point cannot drag
				// the child base along the trunk. Floor the dominant term: a BLENDED DominantTangent can zero every Align.
				constexpr float MinDominantAlign = 0.05f;
				const float Align = FVector3f::DotProduct(CurrentFrame.Tangent, DominantTangent);
				Weight *= (InfluenceIndex == BestInfluenceIndex) ? FMath::Max(MinDominantAlign, Align) : FMath::Max(0.0f, Align);
				if (Weight <= 0.0f)
				{
					continue;
				}

				const float Along = AlongTangents.IsValidIndex(InfluenceIndex) ? AlongTangents[InfluenceIndex] : 0.0f;
				const float RadialDistNorm = RadialDistNorms.IsValidIndex(InfluenceIndex) ? RadialDistNorms[InfluenceIndex] : 0.0f;

				AccumAxis += Weight * (CurrentFrame.Position + Along * CurrentFrame.Tangent);

				// Healthy points track the current scale, but an influence bound to a degenerate tapered tip carries a
				// hugely inflated RadialDistNorm, so ComputeEffectiveRadialScale freezes it at the imported radius instead.
				float EffectiveScale = CurrentFrame.Scale;
				bool bFrozenTip = false;
				float BindScaleForInfluence = 0.0f;
				if (const int32* BindFrameIndex = BudToBindFrame.Find(Bud))
				{
					if (BindFrames.IsValidIndex(*BindFrameIndex))
					{
						BindScaleForInfluence = BindFrames[*BindFrameIndex].Scale;
						EffectiveScale = ComputeEffectiveRadialScale(BindFrames[*BindFrameIndex], CurrentFrame.Scale, BranchMaxBindScale, &bFrozenTip);
					}
				}

				// A vertex bound by BindVertices' last-resort fallback (stray source geometry with no branch near it) carries
				// RadialDistNorm of 10-60x instead of ~1, where growth tracking and the clamp below are both meaningless.
				const bool bImplausibleRadius = RadialDistNorm > MaxPlausibleRadialNorm;
				if (bImplausibleRadius && BindScaleForInfluence > MinScale)
				{
					EffectiveScale = BindScaleForInfluence;
				}

				// Resume-growth inflation clamp: surface detail baked outside the medial radius must not scale past the current
				// point scale. Skipped for a frozen tip or implausible bind, whose EffectiveScale already gives the right radius.
				float RadialMag = RadialDistNorm * EffectiveScale;
				if (!bFrozenTip && !bImplausibleRadius)
				{
					RadialMag = FMath::Min(RadialMag, CurrentFrame.Scale);
				}
				AccumRadialMag += Weight * RadialMag;
				AccumWeight += Weight;

				if (bHaveNormals)
				{
					const int32* BindFrameIndex = BudToBindFrame.Find(Bud);
					if (BindFrameIndex && BindFrames.IsValidIndex(*BindFrameIndex))
					{
						const FSkeletonFrame& BindFrame = BindFrames[*BindFrameIndex];
						const FVector3f BindLocalNormal = MakeBasis(BindFrame).GetTransposed().TransformVector(InOutNormals[VertexIndex]);
						const FVector3f CurrentNormal = MakeBasis(CurrentFrame).TransformVector(BindLocalNormal);
						AccumNormal += Weight * CurrentNormal;
					}
					else
					{
						AccumNormal += Weight * InOutNormals[VertexIndex];
					}
					AccumNormalWeight += Weight;
				}
			}

			if (AccumWeight > UE_KINDA_SMALL_NUMBER)
			{
				const FVector3f Axis = AccumAxis / AccumWeight;
				const float TargetRadialMag = AccumRadialMag / AccumWeight;

				// Basis blended in Pass 1 by tangent-slerp + rigid Up transport: a pure rotation of one orthonormal frame,
				// so it stays exactly orthonormal short of 180 degrees and varies continuously across a crotch.
				const FVector3f BasisUp = DominantUp;
				const FVector3f BasisBinormal = DominantBinormal;

				// Radial direction from the best influence's baked local (Up,Binormal) coordinates, in the blended basis.
				FVector2f RadialDir = RadialLocals.IsValidIndex(BestInfluenceIndex) ? RadialLocals[BestInfluenceIndex] : FVector2f::ZeroVector;
				if (!RadialDir.IsNearlyZero())
				{
					RadialDir = RadialDir.GetSafeNormal();
				}
				const FVector3f Radial = (RadialDir.X * BasisUp + RadialDir.Y * BasisBinormal) * TargetRadialMag;

				InOutPositions[VertexIndex] = Axis + Radial;

				if (bHaveNormals && AccumNormalWeight > UE_KINDA_SMALL_NUMBER)
				{
					const FVector3f Normal = AccumNormal.GetSafeNormal();
					if (!Normal.IsNearlyZero())
					{
						InOutNormals[VertexIndex] = Normal;
					}
				}
			}
			else
			{
				// Every influence resolved but the Align fade zeroed them all -> the vertex stays put while its
				// neighbours deform, which tears the surface between them.
				++DiagNumCollapsed;
			}

			if (bDiagnostics)
			{
				DiagNumDrifted += bVertexDrifted ? 1 : 0;
				const float Displacement = (InOutPositions[VertexIndex] - ImportedPos).Size();
				DiagMaxDisplacement = FMath::Max(DiagMaxDisplacement, Displacement);
				if (bSurvivesCull)
				{
					++DiagNumSurvivors;
					const float DiagLocalScale = FMath::Max(CurrentFrames[BestCurrentIndex].Scale, MinScale);
					const float RelDisplacement = Displacement / DiagLocalScale;
					DiagMaxDisplacementLive = FMath::Max(DiagMaxDisplacementLive, RelDisplacement);
					if (RelDisplacement > LargeDisplacementScaleFactor)
					{
						++DiagNumSurvivorsDisplaced;

						// These few vertices ARE the artifact. A low surviving-weight fraction means the vertex lost the
						// influences holding it in place (cull policy); a large Along means it was bound far off (bind filter).
						if (DiagNumSurvivorsDisplaced <= 32)
						{
							int32 NumLive = 0;
							float LiveWeight = 0.0f;
							for (int32 InfluenceIndex = 0; InfluenceIndex < NumInfluences; ++InfluenceIndex)
							{
								const int32* CurrentPointIndex = BudToCurrentPoint.Find(Buds[InfluenceIndex]);
								if (CurrentPointIndex && CurrentFrames.IsValidIndex(*CurrentPointIndex) && CurrentFrames[*CurrentPointIndex].bValid)
								{
									++NumLive;
									LiveWeight += Weights.IsValidIndex(InfluenceIndex) ? Weights[InfluenceIndex] : 0.0f;
								}
							}

							const FSkeletonFrame& BestCurrentFrame = CurrentFrames[BestCurrentIndex];
							const float BestAlong = AlongTangents.IsValidIndex(BestInfluenceIndex) ? AlongTangents[BestInfluenceIndex] : 0.0f;
							float BindScale = 0.0f;
							float TangentDot = 1.0f;
							if (const int32* BindFrameIndex = BudToBindFrame.Find(Buds[BestInfluenceIndex]))
							{
								if (BindFrames.IsValidIndex(*BindFrameIndex))
								{
									BindScale = BindFrames[*BindFrameIndex].Scale;
									TangentDot = FVector3f::DotProduct(BindFrames[*BindFrameIndex].Tangent, BestCurrentFrame.Tangent);
								}
							}

							UE_LOGF(LogProceduralVegetation, Warning,
								"  PV Skinning offender: vert %d | moved %.1f (%.1fx scale) | influences %d, live %d, live weight %.2f | best bud %d, along %.1f, bind scale %.2f, cur scale %.2f, tangent dot %.3f",
								VertexIndex, Displacement, RelDisplacement, NumInfluences, NumLive, LiveWeight,
								Buds[BestInfluenceIndex], BestAlong, BindScale, BestCurrentFrame.Scale, TangentDot);
						}
					}
				}
			}
		}

		if (bDiagnostics)
		{
			int32 NumFramedPoints = 0;
			for (const FSkeletonFrame& Frame : CurrentFrames)
			{
				NumFramedPoints += Frame.bValid ? 1 : 0;
			}

			UE_LOGF(LogProceduralVegetation, Warning,
				"PV Skinning: %d verts | no-influence %d (empty-binding %d, bud-missing %d, frame-invalid %d) | weight-collapsed %d | drifted %d | max drift %.1f (bud %d) | max displacement %.1f | survivors %d, displaced>%.0fx scale %d, max survivor displacement %.1fx scale | skeleton points %d, framed %d, bind frames %d",
				NumVertices, DiagNumNoInfluence, DiagNumEmptyBinding, DiagNumBudMissing, DiagNumFrameInvalid,
				DiagNumCollapsed, DiagNumDrifted, DiagMaxDrift, DiagWorstDriftBudNumber, DiagMaxDisplacement,
				DiagNumSurvivors, static_cast<double>(LargeDisplacementScaleFactor), DiagNumSurvivorsDisplaced, DiagMaxDisplacementLive,
				CurrentFrames.Num(), NumFramedPoints, BindFrames.Num());
		}

		return true;
	}
}
