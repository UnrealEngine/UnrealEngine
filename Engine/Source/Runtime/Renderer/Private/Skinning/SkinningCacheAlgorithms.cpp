// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheAlgorithms.h"

#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "SceneManagement.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkinningCacheDefinitions.h"
#include "Templates/Greater.h"

namespace UE::SkinningCache
{
	bool CanHandOff(const FHandOffKey& Removed, const FHandOffKey& Registered)
	{
		return Registered.MeshObject != nullptr && Removed.MeshObject == Registered.MeshObject && Removed.RenderData == Registered.RenderData
			&& Removed.NumSlots == Registered.NumSlots && Removed.Use == Registered.Use && Removed.bRequired == Registered.bRequired
			&& Removed.bReportsActiveSlots == Registered.bReportsActiveSlots;
	}
}

namespace UE::SkinningCache::Layout
{
	FSlotWriteDecision DecideSlotWrite(const FSlotTable::FEntry& Entry, const FSlotWriteInputs& Inputs)
	{
		FSlotWriteDecision Decision;
		Decision.CurrentPoseHalf = Entry.CurrentPoseHalf;

		const bool bSkins = Inputs.bPoseChanged || !Entry.bHasPose;

		if (!Inputs.bHasPreviousPositions)
		{
			Decision.Action = bSkins ? ESlotWriteAction::Skin : ESlotWriteAction::None;
			return Decision;
		}

		if (bSkins)
		{
			const bool bRestartsHistory = !Entry.bHasPose || Inputs.bResetsHistory;

			Decision.Action = ESlotWriteAction::Skin;
			Decision.CurrentPoseHalf = uint8(Entry.CurrentPoseHalf ^ 1u);
			Decision.SlotWriteFlags = bRestartsHistory ? SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS : 0u;
		}
		else if (Entry.bWasSkinnedLastPlan)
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

	uint32 GetInstanceStateEntryBits(const FSlotTable::FEntry& Entry)
	{
		if (!Entry.IsActive())
		{
			return SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
		}

		const uint32 OffsetUnits = Entry.Block.Offset / FStorage::Alignment;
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
			Radii.LOD = FMath::Max(Radii.LOD, View.bSelectsLOD ? RadiusSquared * LODScaleSquared : MAX_flt);

			if (View.bRayTraced)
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
			if ((View.bRayTraced && FVector::DistSquared(Center, View.ViewOrigin) <= FMath::Square(double(RayTracingRadius) + Radius)) || View.Frustum.IntersectSphere(Center, Radius))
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

	bool ShouldKeepOlderLOD(int32 AdmittedLOD, EBLASState AdmittedState, int32 RayTracedLOD, int32 MinLOD)
	{
		return AdmittedLOD != INDEX_NONE && RayTracedLOD != AdmittedLOD && RayTracedLOD >= MinLOD && AdmittedState != EBLASState::Built;
	}

	int32 SelectRayTracedLOD(int32 AdmittedLOD, EBLASState AdmittedState, int32 RayTracedLOD, EBLASState RayTracedState, int32 MinLOD)
	{
		if (ShouldKeepOlderLOD(AdmittedLOD, AdmittedState, RayTracedLOD, MinLOD) && IsRayTraceable(RayTracedState))
		{
			return RayTracedLOD;
		}

		return IsRayTraceable(AdmittedState) ? AdmittedLOD : INDEX_NONE;
	}

	int32 GetMaxLOD(const FSkeletalMeshRenderData& RenderData)
	{
		for (int32 LODIndex = RenderData.LODRenderData.Num() - 1; LODIndex > 0; --LODIndex)
		{
			if (RenderData.LODRenderData[LODIndex].GetNumVertices() > 0)
			{
				return LODIndex;
			}
		}
		return 0;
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

	int32 FindLODTableIndex(TConstArrayView<int32> LODTablesByLOD, int32 LODIndex)
	{
		return LODTablesByLOD.IsValidIndex(LODIndex) ? LODTablesByLOD[LODIndex] : INDEX_NONE;
	}
}

namespace UE::SkinningCache::Budget
{
	void SelectRayTracingInitialBuilds(TConstArrayView<FBuildSelectionInput> Inputs, uint64 TriangleCap, TArray<FSlotRef>& OutSlots)
	{
		struct FCandidate
		{
			FSlotRef Ref;
			float Priority = 0.0f;
			uint32 NumTriangles = 0;
			bool bIsUncapped = false;
		};

		OutSlots.Reset();
		TArray<FCandidate, SceneRenderingAllocator> Candidates;

		for (int32 LODTableIndex = 0; LODTableIndex < Inputs.Num(); ++LODTableIndex)
		{
			const FBuildSelectionInput& LODTable = Inputs[LODTableIndex];

			if (!LODTable.UnbuiltSlots)
			{
				continue;
			}

			// Bits past the slot count are zero.
			const uint32 NumTrianglesPerSlot = FMath::Max(LODTable.NumTrianglesPerSlot, 1u);
			const int32 NumWords = FBitSet::CalculateNumWords(LODTable.UnbuiltSlots->Num());

			for (int32 WordIndex = 0; WordIndex < NumWords; ++WordIndex)
			{
				uint32 Unbuilt = LODTable.UnbuiltSlots->GetData()[WordIndex];

				while (Unbuilt != 0)
				{
					const uint32 Slot = uint32(WordIndex) * NumBitsPerDWORD + FMath::CountTrailingZeros(Unbuilt);
					Unbuilt &= Unbuilt - 1;

					const float Priority = LODTable.SlotPriorities.IsValidIndex(int32(Slot)) ? LODTable.SlotPriorities[Slot] : 0.0f;
					Candidates.Add(
					{
						  .Ref = { .LODTableIndex = LODTableIndex, .Slot = Slot }
						, .Priority = Priority
						, .NumTriangles = NumTrianglesPerSlot
						, .bIsUncapped = LODTable.bIsUncapped
					});
				}
			}
		}

		Algo::StableSort(Candidates, [](const FCandidate& A, const FCandidate& B)
		{
			return A.bIsUncapped != B.bIsUncapped ? A.bIsUncapped : A.Priority > B.Priority;
		});

		const uint64 Cap = TriangleCap > 0 ? TriangleCap : MAX_uint64;
		uint64 NumTriangles = 0;

		for (const FCandidate& Candidate : Candidates)
		{
			// The first slot always fits.
			if (!Candidate.bIsUncapped && !OutSlots.IsEmpty() && NumTriangles + Candidate.NumTriangles > Cap)
			{
				break;
			}

			OutSlots.Add(Candidate.Ref);
			NumTriangles += Candidate.NumTriangles;
		}
	}

	int32 SelectRasterEntries(TArrayView<FRasterEntryCandidate> Candidates, uint64 AvailableSize)
	{
		Algo::StableSortBy(Candidates, [](const FRasterEntryCandidate& Candidate) { return -Candidate.Priority; });

		uint64 UsedSize = 0;
		for (int32 Index = 0; Index < Candidates.Num(); ++Index)
		{
			UsedSize += Candidates[Index].Size;
			if (UsedSize > AvailableSize)
			{
				return Index;
			}
		}
		return Candidates.Num();
	}

	uint64 AdmitRayTracingSlots(TConstArrayView<FRayTracingCandidate> Candidates, uint64 BudgetBytes, TArrayView<int32> OutLODs)
	{
		check(OutLODs.Num() == Candidates.Num());
		uint64 UsedBytes = 0;

		const auto FindFinestTableLOD = [](const FRayTracingCandidate& Candidate)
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

		const auto FindCoverageLOD = [](const FRayTracingCandidate& Candidate)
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

		// Non-negative float bits order like the floats.
		TArray<uint64, SceneRenderingAllocator> Keys;
		Keys.SetNumUninitialized(Candidates.Num());

		for (int32 Index = 0; Index < Candidates.Num(); ++Index)
		{
			const float Rank = FMath::Max(Candidates[Index].Priority, 0.0f);
			Keys[Index] = (uint64(FMath::AsUInt(Rank)) << 31) | uint64(MAX_int32 - Index);
		}

		Algo::Sort(Keys, TGreater<uint64>());

		TArray<int32, SceneRenderingAllocator> Order;
		Order.SetNumUninitialized(Candidates.Num());

		for (int32 Index = 0; Index < Keys.Num(); ++Index)
		{
			Order[Index] = MAX_int32 - int32(Keys[Index] & MAX_int32);
		}

		// Strictly closest first: once a slot does not fit, no farther slot is admitted, even a cheaper one.
		bool bBudgetFull = false;

		for (int32 Index : Order)
		{
			const FRayTracingCandidate& Candidate = Candidates[Index];

			const int32 CoverageLOD = FindCoverageLOD(Candidate);
			if (CoverageLOD == INDEX_NONE)
			{
				OutLODs[Index] = INDEX_NONE;
				continue;
			}

			const uint64 Cost = Candidate.CostByLOD[CoverageLOD];
			bBudgetFull |= UsedBytes + Cost > BudgetBytes;

			if (bBudgetFull)
			{
				OutLODs[Index] = INDEX_NONE;
				continue;
			}

			OutLODs[Index] = CoverageLOD;
			UsedBytes += Cost;
		}

		for (int32 Index : Order)
		{
			const FRayTracingCandidate& Candidate = Candidates[Index];

			const int32 CoverageLOD = OutLODs[Index];
			if (CoverageLOD == INDEX_NONE)
			{
				continue;
			}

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
	void GroupSlotWriteRanges(TConstArrayView<FSlotWriteRange> Ranges, TArray<uint32>& SlotWrites, uint32 SlotWriteWords, TArray<FSlotWriteRange>& OutGroups)
	{
		OutGroups.Reset();

		if (Ranges.IsEmpty())
		{
			return;
		}

		// Ranges of one source key and pose count become adjacent; a stable sort keeps their order of appearance.
		TArray<int32, TInlineAllocator<64>> SortedRanges;
		SortedRanges.SetNumUninitialized(Ranges.Num());

		for (int32 RangeIndex = 0; RangeIndex < Ranges.Num(); ++RangeIndex)
		{
			SortedRanges[RangeIndex] = RangeIndex;
		}

		const auto IsSameGroup = [&Ranges](int32 A, int32 B)
		{
			return Ranges[A].SourceKey == Ranges[B].SourceKey && Ranges[A].bHasPreviousPositions == Ranges[B].bHasPreviousPositions;
		};

		Algo::StableSort(SortedRanges, [&Ranges](int32 A, int32 B)
		{
			if (Ranges[A].SourceKey != Ranges[B].SourceKey)
			{
				return Ranges[A].SourceKey < Ranges[B].SourceKey;
			}

			return int32(Ranges[A].bHasPreviousPositions) < int32(Ranges[B].bHasPreviousPositions);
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

		TArray<uint32> GroupedSlotWrites;
		GroupedSlotWrites.Reserve(SlotWrites.Num());

		for (const FGroupRange& GroupRange : GroupRanges)
		{
			const FSlotWriteRange& FirstRange = Ranges[SortedRanges[GroupRange.FirstSorted]];
			FSlotWriteRange& Group = OutGroups.AddDefaulted_GetRef();
			Group.SourceKey = FirstRange.SourceKey;
			Group.SourceIndex = FirstRange.SourceIndex;
			Group.bHasPreviousPositions = FirstRange.bHasPreviousPositions;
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
