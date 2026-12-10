// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheAlgorithms.h"

#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "SceneManagement.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"
#include "Templates/Greater.h"

namespace UE::SkinningCache
{
	bool CanHandOff(const FHandOffKey& Removed, const FHandOffKey& Registered)
	{
		return Registered.MeshObject != nullptr && Removed.MeshObject == Registered.MeshObject && Removed.RenderData == Registered.RenderData
			&& Removed.NumSlots == Registered.NumSlots && Removed.Use == Registered.Use && Removed.bIsRequired == Registered.bIsRequired
			&& Removed.bHasActiveSlotProvider == Registered.bHasActiveSlotProvider && Removed.bHasWPO == Registered.bHasWPO;
	}

	bool HasVertexStreams(EMeshKind MeshKind, EUse Use, bool bHasWPO)
	{
		if (MeshKind != EMeshKind::Single)
		{
			return false;
		}

		return EnumHasAnyFlags(Use, EUse::Raster) || bHasWPO;
	}

	FPrimitiveDesc MakePrimitiveDesc(const FPrimitiveDescInputs& Inputs)
	{
		check(Inputs.MeshKind == EMeshKind::Single || !Inputs.bUsesWorldPositionOffset);

		FPrimitiveDesc Desc;
		Desc.MeshObject = Inputs.MeshObject;
		Desc.RasterMode = Inputs.RasterMode;
		Desc.bIsRequired = Inputs.bIsRequired;

		const bool bIsRasterEligible = EnumHasAnyFlags(Inputs.Eligibility, ESkinningCacheEligibility::Raster);
		const bool bIsRayTracingEligible = EnumHasAnyFlags(Inputs.Eligibility, ESkinningCacheEligibility::RayTracing);
		const EUse Use = (bIsRasterEligible ? EUse::Raster : EUse::None) | (bIsRayTracingEligible ? EUse::RayTracing : EUse::None);

		if (Inputs.MeshKind == EMeshKind::Single)
		{
			if (Use == EUse::None)
			{
				return Desc;
			}

			Desc.NumSlots = 1;
			Desc.MeshKind = EMeshKind::Single;
			Desc.RasterLODMask = Inputs.RasterLODMask;
			Desc.bHasWPO = bIsRayTracingEligible && Inputs.bUsesWorldPositionOffset;
		}
		else
		{
			// Batched primitives share transforms across primitives.
			if (Inputs.bIsBatched)
			{
				return Desc;
			}

			Desc.NumSlots = Inputs.NumUniqueAnimations;
			Desc.bHasActiveSlotProvider = Inputs.bHasActiveSlotProvider;
		}

		Desc.Use = Use;
		Desc.PreviousMeshObject = Inputs.PreviousMeshObject;
		return Desc;
	}

	void AdvanceSingleMeshPose(FSingleMeshPose& Pose, const FBoneUpdate& Update)
	{
		const bool bRepeatsPose = Update.PoseKey.IsSet() && (Update.PoseKey == Pose.PoseKey);
		if (bRepeatsPose && !Update.bResetsHistory)
		{
			return;
		}

		++Pose.Revision;
		Pose.PoseKey = Update.PoseKey;

		if (Update.bResetsHistory)
		{
			Pose.HistoryResetRevision = Pose.Revision;
		}
	}

	EPoseUpdate GetSingleMeshPoseUpdate(const TOptional<uint32>& SelectedRevision, const FSingleMeshPose& Pose)
	{
		if (!SelectedRevision.IsSet())
		{
			const bool bResetsHistorySinceCreated = (Pose.Revision > 1) || (Pose.HistoryResetRevision != 0);
			return bResetsHistorySinceCreated ? EPoseUpdate::ResetsHistory : EPoseUpdate::Replaced;
		}

		const uint32 NumUpdates = Pose.Revision - SelectedRevision.GetValue();
		if (NumUpdates == 0)
		{
			return EPoseUpdate::None;
		}

		const bool bHasHistoryReset = int32(Pose.HistoryResetRevision - SelectedRevision.GetValue()) > 0;
		const bool bResetsHistory = (NumUpdates > 1) || bHasHistoryReset;
		return bResetsHistory ? EPoseUpdate::ResetsHistory : EPoseUpdate::Changed;
	}

	FBoneLayout MakeBoneLayout(TConstArrayView<FSkelMeshRenderSection> Sections, TConstArrayView<FBoneIndexType> UnifiedBoneMap, uint32 NumVertices, uint32 MaxSpanVertices)
	{
		check(MaxSpanVertices > 0);

		FBoneLayout Layout;

		const auto AddSpans = [&Layout, MaxSpanVertices](uint32 FirstVertex, uint32 NumRangeVertices, uint32 BoneOffset)
		{
			for (uint32 Offset = 0; Offset < NumRangeVertices; Offset += MaxSpanVertices)
			{
				const uint32 NumSpanVertices = FMath::Min(NumRangeVertices - Offset, MaxSpanVertices);
				Layout.Spans.Add({ .FirstVertex = FirstVertex + Offset, .NumVertices = NumSpanVertices, .BoneOffset = BoneOffset });
			}
		};

		if (!UnifiedBoneMap.IsEmpty())
		{
			AddSpans(0, NumVertices, 0);
			Layout.BoneMap.Append(UnifiedBoneMap);
			return Layout;
		}

		Layout.Spans.Reserve(Sections.Num());

		for (const FSkelMeshRenderSection& Section : Sections)
		{
			if (!Section.IsValid())
			{
				continue;
			}

			AddSpans(Section.BaseVertexIndex, Section.NumVertices, uint32(Layout.BoneMap.Num()));
			Layout.BoneMap.Append(Section.BoneMap);
		}

		return Layout;
	}

	bool IsBoneMapGatherRequired(EMeshKind MeshKind, EBoneTransformStorageMode StorageMode, int32 EntryLODIndex, int32 PoseLODIndex)
	{
		if (MeshKind != EMeshKind::Single)
		{
			return false;
		}

		return (StorageMode == EBoneTransformStorageMode::Direct) || (EntryLODIndex != PoseLODIndex);
	}

	TConstArrayView<FMatrix44f> GetSkeletonBoneTransforms(const FSkeletalMeshObject& MeshObject)
	{
		const FSkeletalMeshObject::FBoneTransforms Transforms = MeshObject.GetBoneTransforms();
		return Transforms.RayTracingTransforms.IsEmpty() ? Transforms.CurrentTransforms : Transforms.RayTracingTransforms;
	}

	uint32 GatherBoneTransforms(TArray<FCompressedBoneTransform, SceneRenderingAllocator>& OutTransforms, TConstArrayView<FBoneIndexType> BoneMap, TConstArrayView<FMatrix44f> Transforms)
	{
		const int32 FirstTransform = OutTransforms.AddUninitialized(BoneMap.Num());
		FCompressedBoneTransform* Transform = OutTransforms.GetData() + FirstTransform;

		for (const FBoneIndexType Bone : BoneMap)
		{
			if (Transforms.IsValidIndex(Bone))
			{
				StoreCompressedBoneTransform(*Transform, Transforms[Bone]);
			}
			else
			{
				SetCompressedBoneTransformIdentity(*Transform);
			}

			++Transform;
		}

		return uint32(FirstTransform);
	}
}

namespace UE::SkinningCache::Layout
{
	FSlotWriteDecision SelectSlotWrite(const FSlotEntries::FEntry& Entry, const FSlotWriteInputs& Inputs)
	{
		FSlotWriteDecision Decision;
		Decision.CurrentPoseHalf = Entry.CurrentPoseHalf;

		const bool bIsReplaced = (Inputs.PoseUpdate == EPoseUpdate::Replaced);
		const bool bIsSkinnedThisFrame = !Inputs.bIsFirstPlanOfFrame && Entry.bWasSkinnedLastPlan && !bIsReplaced;
		const bool bIsPlannedThisFrameWithoutSkin = !Inputs.bIsFirstPlanOfFrame && !bIsSkinnedThisFrame;
		const bool bWasSkinnedLastFrame = Inputs.bIsFirstPlanOfFrame && Entry.bWasSkinnedLastPlan;
		const bool bHasPoseUpdate = (Inputs.PoseUpdate != EPoseUpdate::None);
		const bool bSkins = Inputs.bHasPoseChanged || !Entry.bHasPose || (Inputs.bIsAnimated && (!bIsSkinnedThisFrame || bHasPoseUpdate));
		Decision.bWasSkinnedLastPlan = bSkins || bIsSkinnedThisFrame;
		Decision.bIsRepeatedSkin = bSkins && bIsSkinnedThisFrame && !bHasPoseUpdate;

		if (!Inputs.bHasPreviousPositions)
		{
			Decision.Action = bSkins ? ESlotWriteAction::Skin : ESlotWriteAction::None;
			return Decision;
		}

		if (bSkins)
		{
			const bool bRestartsHistory = !Entry.bHasPose || (Inputs.PoseUpdate == EPoseUpdate::ResetsHistory);

			Decision.Action = ESlotWriteAction::Skin;
			Decision.CurrentPoseHalf = bIsPlannedThisFrameWithoutSkin ? Entry.CurrentPoseHalf : uint8(Entry.CurrentPoseHalf ^ 1u);
			Decision.SlotWriteFlags = bRestartsHistory ? SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS : 0u;
		}
		else if (bWasSkinnedLastFrame)
		{
			Decision.Action = ESlotWriteAction::Hold;
			Decision.SlotWriteFlags = SKINNING_CACHE_SLOT_WRITE_HOLD;
		}
		else
		{
			return Decision;
		}

		Decision.SlotWriteFlags |= (Decision.CurrentPoseHalf != 0) ? SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF : 0u;
		return Decision;
	}

	uint32 GetInstanceStateEntryBits(const FSlotEntries::FEntry& Entry)
	{
		if (!Entry.HasPreviousPose())
		{
			return SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
		}

		const uint32 OffsetUnits = Entry.Block.Offset / SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
		check(OffsetUnits < SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK);

		return OffsetUnits | ((Entry.CurrentPoseHalf != 0) ? SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF : 0u);
	}
}

namespace UE::SkinningCache::Views
{
	FScreenRadii ComputeScreenRadii(const FVector& Center, float Radius, TConstArrayView<FViewSnapshot> Views, float LODRadiusScale)
	{
		const float LODScaleSquared = FMath::Square(FMath::Clamp(LODRadiusScale, 0.25f, 1.0f));
		FScreenRadii Radii;

		for (const FViewSnapshot& View : Views)
		{
			const float RadiusSquared = ComputeBoundsScreenRadiusSquared(FVector4(Center, 1.0f), Radius, FVector4(View.ViewOrigin, 1.0f), View.ViewToClip);
			Radii.LOD = FMath::Max(Radii.LOD, View.bIsLODSelectionView ? RadiusSquared * LODScaleSquared : MAX_flt);

			if (View.bIsRayTraced)
			{
				Radii.RayTracing = FMath::Max(Radii.RayTracing, RadiusSquared);
			}
		}

		return Radii;
	}

	bool IsInstanceInViews(const FVector& Center, float Radius, TConstArrayView<FViewSnapshot> Views, float RayTracingRadius)
	{
		for (const FViewSnapshot& View : Views)
		{
			if ((View.bIsRayTraced && FVector::DistSquared(Center, View.ViewOrigin) <= FMath::Square(double(RayTracingRadius) + Radius)) || View.Frustum.IntersectSphere(Center, Radius))
			{
				return true;
			}
		}
		return false;
	}

	FInstanceLODSphere MakeInstanceLODSphere(const FMatrix& InstanceToWorld, const FVector3f& LocalCenter, const FVector3f& LocalExtent)
	{
		FInstanceLODSphere Sphere;
		Sphere.Center = InstanceToWorld.TransformPosition(FVector(LocalCenter));
		Sphere.Radius = float((FVector(LocalExtent) * InstanceToWorld.GetScaleVector()).Size());
		return Sphere;
	}
}

namespace UE::SkinningCache::LODSelection
{
	int32 SelectScreenSizeLOD(float ScreenRadiusSquared, TConstArrayView<float> ScreenSizes, TConstArrayView<float> Hysteresis, int32 CurrentLOD)
	{
		// Worst to best LOD; LOD 0 when no boundary is passed.
		for (int32 LOD = ScreenSizes.Num() - 1; LOD > 0; --LOD)
		{
			float ScreenSize = ScreenSizes[LOD];

			// Moving to a better LOD needs the hysteresis margin.
			if (LOD <= CurrentLOD && Hysteresis.IsValidIndex(LOD))
			{
				ScreenSize += Hysteresis[LOD];
			}

			if (FMath::Square(ScreenSize * 0.5f) > ScreenRadiusSquared)
			{
				return LOD;
			}
		}

		return 0;
	}

	int32 SelectRasterLOD(float ScreenRadiusSquared, const FRasterLODRules& Rules, int32 CurrentLOD)
	{
		const int32 ScreenSizeLOD = SelectScreenSizeLOD(ScreenRadiusSquared, Rules.ScreenSizes, Rules.Hysteresis, CurrentLOD);
		return FMath::Clamp(ScreenSizeLOD + Rules.LODBias, Rules.MinLOD, Rules.MaxLOD);
	}

	int32 SelectRayTracingLOD(int32 LOD, int32 GlobalLODBias, int32 RayTracingMinLOD, int32 MinLOD, int32 NumLODs)
	{
		const int32 MaxLOD = FMath::Max(NumLODs - 1, 0);
		const int32 RayTracingLOD = FMath::Clamp(FMath::Max(LOD + FMath::Max(GlobalLODBias, 0), RayTracingMinLOD), LOD, MaxLOD);
		return FMath::Clamp(RayTracingLOD, FMath::Min(MinLOD, MaxLOD), MaxLOD);
	}

	int32 GetFirstStreamedLOD(const FSkeletalMeshRenderData& RenderData)
	{
		return FMath::Max(int32(RenderData.CurrentFirstLODIdx), int32(RenderData.PendingFirstLODIdx));
	}

	FLODRange GetResidentLODRange(const FSkeletalMeshRenderData& RenderData, int32 MaxLOD)
	{
		const int32 FirstResidentLOD = FMath::Clamp(int32(RenderData.CurrentFirstLODIdx), 0, MaxLOD);
		return { .Min = int8(FirstResidentLOD), .Max = int8(MaxLOD) };
	}

	FLODRange GetSelectableLODRange(int32 MeshObjectMinLOD, const FSkeletalMeshRenderData& RenderData, int32 MaxLOD)
	{
		const int32 FirstStreamedLOD = GetFirstStreamedLOD(RenderData);
		const int32 MinLOD = FMath::Clamp(FMath::Max(MeshObjectMinLOD, FirstStreamedLOD), 0, MaxLOD);
		return { .Min = int8(MinLOD), .Max = int8(MaxLOD) };
	}

	int32 FindLODHandle(TConstArrayView<int32> LODHandles, int32 LODIndex)
	{
		return LODHandles.IsValidIndex(LODIndex) ? LODHandles[LODIndex] : INDEX_NONE;
	}
}

namespace UE::SkinningCache::Budget
{
	uint64 SelectRayTracingInitialBuilds(TArrayView<FRayTracingBuildCandidate> Candidates, uint64 TriangleCap, TArray<FSlotRef>& OutSlots)
	{
		OutSlots.Reset();

		Algo::StableSort(Candidates, [](const FRayTracingBuildCandidate& A, const FRayTracingBuildCandidate& B)
		{
			return (A.bIsRequired != B.bIsRequired) ? A.bIsRequired : (A.Priority > B.Priority);
		});

		const uint64 Cap = TriangleCap > 0 ? TriangleCap : MAX_uint64;
		uint64 NumTriangles = 0;

		for (const FRayTracingBuildCandidate& Candidate : Candidates)
		{
			// The first slot always fits.
			const uint32 NumCandidateTriangles = FMath::Max(Candidate.NumTriangles, 1u);
			if (!Candidate.bIsRequired && !OutSlots.IsEmpty() && NumTriangles + NumCandidateTriangles > Cap)
			{
				break;
			}

			OutSlots.Add(Candidate.Ref);
			NumTriangles += NumCandidateTriangles;
		}

		return NumTriangles;
	}

	ERasterAdmission FRasterBudget::AdmitPrimitive(bool bIsRequired, bool bIsEligible, uint64 RequestedBytes)
	{
		if (!bIsRequired && !bIsEligible)
		{
			return ERasterAdmission::Ineligible;
		}

		const bool bFitsBudget = (AdmittedBytes + RequestedBytes <= BudgetBytes);
		if (!bFitsBudget && !bIsRequired)
		{
			return ERasterAdmission::Rejected;
		}

		AdmittedBytes += RequestedBytes;
		return ERasterAdmission::Cached;
	}

	ERasterMode SelectRasterMode(bool bIsRequired, ERasterAdmission Admission, bool bHasAllRasterEntries)
	{
		const bool bIsCached = (Admission == ERasterAdmission::Cached) && bHasAllRasterEntries;
		return (bIsRequired || bIsCached) ? ERasterMode::Cache : ERasterMode::Inline;
	}

	uint64 AdmitRayTracingSlots(TConstArrayView<FRayTracingSlotCandidate> Candidates, uint64 BudgetBytes, float CurrentPriorityScale, TArrayView<int32> OutLODs)
	{
		check(OutLODs.Num() == Candidates.Num());
		uint64 UsedBytes = 0;

		const auto FindFinestTableLOD = [](const FRayTracingSlotCandidate& Candidate)
		{
			for (int32 LOD = Candidate.DesiredLOD; LOD <= Candidate.MaxLOD; ++LOD)
			{
				if (Candidate.CostByLOD[LOD] != 0)
				{
					return LOD;
				}
			}
			return int32(INDEX_NONE);
		};

		const auto FindCoverageLOD = [](const FRayTracingSlotCandidate& Candidate)
		{
			for (int32 LOD = Candidate.MaxLOD; LOD >= Candidate.DesiredLOD; --LOD)
			{
				if (Candidate.CostByLOD[LOD] != 0)
				{
					return LOD;
				}
			}
			return int32(INDEX_NONE);
		};

		if (BudgetBytes == 0)
		{
			for (int32 Index = 0; Index < Candidates.Num(); ++Index)
			{
				const int32 LOD = FindFinestTableLOD(Candidates[Index]);
				OutLODs[Index] = LOD;
				UsedBytes += (LOD != INDEX_NONE) ? Candidates[Index].CostByLOD[LOD] : 0;
			}
			return UsedBytes;
		}

		const float HysteresisScale = FMath::Max(CurrentPriorityScale, 1.0f);

		// Coverage: the coarsest LOD with a table. When every candidate's fits, the priority order admits them all.
		uint64 NumCoverageBytes = 0;

		for (int32 Index = 0; Index < Candidates.Num(); ++Index)
		{
			const int32 CoverageLOD = FindCoverageLOD(Candidates[Index]);
			OutLODs[Index] = CoverageLOD;
			NumCoverageBytes += (CoverageLOD != INDEX_NONE) ? Candidates[Index].CostByLOD[CoverageLOD] : 0;
		}

		// Non-negative float bits order like the floats.
		TArray<uint64, SceneRenderingAllocator> Keys;
		Keys.Reserve(Candidates.Num());

		if (NumCoverageBytes <= BudgetBytes)
		{
			UsedBytes = NumCoverageBytes;
		}
		else
		{
			Keys.SetNumUninitialized(Candidates.Num());

			for (int32 Index = 0; Index < Candidates.Num(); ++Index)
			{
				const FRayTracingSlotCandidate& Candidate = Candidates[Index];
				const float Scale = Candidate.HasCurrentLOD() ? HysteresisScale : 1.0f;
				const float Rank = FMath::Max(Candidate.Priority * Scale, 0.0f);
				Keys[Index] = (uint64(FMath::AsUInt(Rank)) << 31) | uint64(MAX_int32 - Index);
			}

			Algo::Sort(Keys, TGreater<uint64>());

			// Strictly closest first: once a slot does not fit, no farther slot is admitted, even a cheaper one.
			bool bBudgetFull = false;

			for (const uint64 Key : Keys)
			{
				const int32 Index = MAX_int32 - int32(Key & MAX_int32);
				const int32 CoverageLOD = OutLODs[Index];
				if (CoverageLOD == INDEX_NONE)
				{
					continue;
				}

				const uint64 Cost = Candidates[Index].CostByLOD[CoverageLOD];
				bBudgetFull |= UsedBytes + Cost > BudgetBytes;

				if (bBudgetFull)
				{
					OutLODs[Index] = INDEX_NONE;
					continue;
				}

				UsedBytes += Cost;
			}
		}

		// Refinement order: admitted slots with a table finer than their coverage LOD; those whose current LOD is finer rank with the hysteresis.
		Keys.Reset();

		for (int32 Index = 0; Index < Candidates.Num(); ++Index)
		{
			const int32 CoverageLOD = OutLODs[Index];
			if (CoverageLOD == INDEX_NONE)
			{
				continue;
			}

			const FRayTracingSlotCandidate& Candidate = Candidates[Index];
			const bool bIsRefinable = (FindFinestTableLOD(Candidate) < CoverageLOD);
			if (!bIsRefinable)
			{
				continue;
			}

			const bool bIsCurrentlyRefined = Candidate.HasCurrentLOD() && (Candidate.CurrentLOD < CoverageLOD);
			const float Scale = bIsCurrentlyRefined ? HysteresisScale : 1.0f;
			const float Rank = FMath::Max(Candidate.Priority * Scale, 0.0f);
			Keys.Add((uint64(FMath::AsUInt(Rank)) << 31) | uint64(MAX_int32 - Index));
		}

		Algo::Sort(Keys, TGreater<uint64>());

		for (const uint64 Key : Keys)
		{
			const int32 Index = MAX_int32 - int32(Key & MAX_int32);
			const FRayTracingSlotCandidate& Candidate = Candidates[Index];

			const int32 CoverageLOD = OutLODs[Index];
			const uint64 CoverageCost = Candidate.CostByLOD[CoverageLOD];

			for (int32 LOD = Candidate.DesiredLOD; LOD < CoverageLOD; ++LOD)
			{
				const uint64 Cost = Candidate.CostByLOD[LOD];
				if (Cost == 0)
				{
					continue;
				}

				const uint64 UsedWithLOD = UsedBytes - CoverageCost + Cost;
				if (UsedWithLOD <= BudgetBytes)
				{
					OutLODs[Index] = LOD;
					UsedBytes = UsedWithLOD;
					break;
				}
			}
		}

		return UsedBytes;
	}
}

namespace UE::SkinningCache::Dispatch
{
	void GroupSlotWriteRanges(
		TConstArrayView<FSlotWriteRange> Ranges,
		TArray<uint32, SceneRenderingAllocator>& SlotWrites,
		uint32 SlotWriteWords,
		TArray<FSlotWriteRange, SceneRenderingAllocator>& OutGroups)
	{
		OutGroups.Reset();

		if (Ranges.IsEmpty())
		{
			return;
		}

		TArray<int32, TInlineAllocator<64>> SortedRanges;
		SortedRanges.SetNumUninitialized(Ranges.Num());

		for (int32 RangeIndex = 0; RangeIndex < Ranges.Num(); ++RangeIndex)
		{
			SortedRanges[RangeIndex] = RangeIndex;
		}

		const auto IsSameGroup = [&Ranges](int32 A, int32 B)
		{
			return Ranges[A].SourceHandle == Ranges[B].SourceHandle
				&& Ranges[A].EntryKind == Ranges[B].EntryKind
				&& Ranges[A].BoneTransformBuffer == Ranges[B].BoneTransformBuffer;
		};

		Algo::StableSort(SortedRanges, [&Ranges](int32 A, int32 B)
		{
			if (Ranges[A].SourceHandle != Ranges[B].SourceHandle)
			{
				return Ranges[A].SourceHandle < Ranges[B].SourceHandle;
			}

			if (Ranges[A].EntryKind != Ranges[B].EntryKind)
			{
				return int32(Ranges[A].EntryKind) < int32(Ranges[B].EntryKind);
			}

			return int32(Ranges[A].BoneTransformBuffer) < int32(Ranges[B].BoneTransformBuffer);
		});

		struct FGroupRange
		{
			int32 FirstSorted = 0;
			int32 EndSorted = 0;
		};

		TArray<FGroupRange, TInlineAllocator<16>> GroupRanges;

		for (int32 Sorted = 0; Sorted < SortedRanges.Num(); ++Sorted)
		{
			const bool bStartsGroup = (Sorted == 0) || !IsSameGroup(SortedRanges[Sorted - 1], SortedRanges[Sorted]);
			if (bStartsGroup)
			{
				GroupRanges.Add({ .FirstSorted = Sorted, .EndSorted = Sorted + 1 });
				continue;
			}

			GroupRanges.Last().EndSorted = Sorted + 1;
		}

		Algo::Sort(GroupRanges, [&SortedRanges](const FGroupRange& A, const FGroupRange& B)
		{
			return SortedRanges[A.FirstSorted] < SortedRanges[B.FirstSorted];
		});

		TArray<uint32, SceneRenderingAllocator> GroupedSlotWrites;
		GroupedSlotWrites.Reserve(SlotWrites.Num());

		for (const FGroupRange& GroupRange : GroupRanges)
		{
			const FSlotWriteRange& FirstRange = Ranges[SortedRanges[GroupRange.FirstSorted]];
			FSlotWriteRange& Group = OutGroups.AddDefaulted_GetRef();
			Group.SourceHandle = FirstRange.SourceHandle;
			Group.EntryKind = FirstRange.EntryKind;
			Group.BoneTransformBuffer = FirstRange.BoneTransformBuffer;
			Group.FirstSlotWrite = uint32(GroupedSlotWrites.Num()) / SlotWriteWords;

			for (int32 Sorted = GroupRange.FirstSorted; Sorted < GroupRange.EndSorted; ++Sorted)
			{
				const FSlotWriteRange& Range = Ranges[SortedRanges[Sorted]];
				GroupedSlotWrites.Append(&SlotWrites[Range.FirstSlotWrite * SlotWriteWords], Range.NumSlotWrites * SlotWriteWords);
				Group.NumSlotWrites += Range.NumSlotWrites;
			}
		}

		SlotWrites = MoveTemp(GroupedSlotWrites);
	}
}
