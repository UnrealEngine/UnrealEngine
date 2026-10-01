// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheUtils.h"

#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "SceneManagement.h"
#include "Templates/Greater.h"

namespace UE::SkinningCache
{
	void SelectRayTracingInitialBuilds(TConstArrayView<FBuildSelectionInput> Inputs, uint64 TriangleCap, TArray<FSlotRef>& OutSlots)
	{
		struct FCandidate
		{
			FSlotRef Ref;
			float Priority = 0.0f;
			uint32 NumTriangles = 0;
		};

		OutSlots.Reset();
		TArray<FCandidate, SceneRenderingAllocator> Candidates;

		for (int32 LODTableIndex = 0; LODTableIndex < Inputs.Num(); ++LODTableIndex)
		{
			const FBuildSelectionInput& LODTable = Inputs[LODTableIndex];

			if (!LODTable.ActiveBits || !LODTable.BuiltBits)
			{
				continue;
			}

			// Bits past the slot count are zero.
			const uint32 NumTrianglesPerSlot = FMath::Max(LODTable.NumTrianglesPerSlot, 1u);
			const int32 NumWords = FBitSet::CalculateNumWords(LODTable.ActiveBits->Num());

			for (int32 WordIndex = 0; WordIndex < NumWords; ++WordIndex)
			{
				uint32 Unbuilt = LODTable.ActiveBits->GetData()[WordIndex] & ~LODTable.BuiltBits->GetData()[WordIndex];

				while (Unbuilt != 0)
				{
					const uint32 Slot = uint32(WordIndex) * NumBitsPerDWORD + FMath::CountTrailingZeros(Unbuilt);
					Unbuilt &= Unbuilt - 1;

					const float Priority = (LODTable.SlotPriorities && LODTable.SlotPriorities->IsValidIndex(int32(Slot))) ? (*LODTable.SlotPriorities)[Slot] : 0.0f;
					Candidates.Add({ { LODTableIndex, Slot }, Priority, NumTrianglesPerSlot });
				}
			}
		}

		Algo::StableSort(Candidates, [](const FCandidate& A, const FCandidate& B)
		{
			return A.Priority > B.Priority;
		});

		const uint64 Cap = TriangleCap > 0 ? TriangleCap : MAX_uint64;
		uint64 NumTriangles = 0;

		for (const FCandidate& Candidate : Candidates)
		{
			// The first slot always fits.
			if (!OutSlots.IsEmpty() && NumTriangles + Candidate.NumTriangles > Cap)
			{
				break;
			}

			OutSlots.Add(Candidate.Ref);
			NumTriangles += Candidate.NumTriangles;
		}
	}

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

	int32 SelectRayTracingLOD(int32 LOD, int32 GlobalLODBias, int32 RayTracingMinLOD, int32 FirstResidentLOD, int32 NumLODs)
	{
		const int32 CoarsestLOD = FMath::Max(NumLODs - 1, 0);
		const int32 RayTracingLOD = FMath::Clamp(FMath::Max(LOD + FMath::Max(GlobalLODBias, 0), RayTracingMinLOD), LOD, CoarsestLOD);
		return FMath::Clamp(RayTracingLOD, FMath::Min(FirstResidentLOD, CoarsestLOD), CoarsestLOD);
	}

	uint64 AdmitRayTracingSlots(TConstArrayView<FRayTracingCandidate> Candidates, uint64 BudgetBytes, float ResidentMargin, TArrayView<int32> OutLODs)
	{
		check(OutLODs.Num() == Candidates.Num());
		uint64 UsedBytes = 0;

		if (BudgetBytes == 0)
		{
			for (int32 Index = 0; Index < Candidates.Num(); ++Index)
			{
				OutLODs[Index] = Candidates[Index].DesiredLOD;
				UsedBytes += Candidates[Index].CostByLOD[Candidates[Index].DesiredLOD];
			}
			return UsedBytes;
		}

		// Non-negative float bits order like the floats.
		TArray<uint64, SceneRenderingAllocator> Keys;
		Keys.SetNumUninitialized(Candidates.Num());

		for (int32 Index = 0; Index < Candidates.Num(); ++Index)
		{
			const FRayTracingCandidate& Candidate = Candidates[Index];
			const float Rank = FMath::Max(Candidate.ResidentLOD != INDEX_NONE ? Candidate.Priority * (1.0f + ResidentMargin) : Candidate.Priority, 0.0f);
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
			const uint64 Cost = Candidate.CostByLOD[Candidate.CoarsestLOD];
			bBudgetFull |= UsedBytes + Cost > BudgetBytes;

			if (bBudgetFull)
			{
				OutLODs[Index] = INDEX_NONE;
				continue;
			}

			OutLODs[Index] = Candidate.CoarsestLOD;
			UsedBytes += Cost;
		}

		for (int32 Index : Order)
		{
			const FRayTracingCandidate& Candidate = Candidates[Index];

			if (OutLODs[Index] == INDEX_NONE)
			{
				continue;
			}

			const uint64 CoverageCost = Candidate.CostByLOD[Candidate.CoarsestLOD];

			for (int32 LOD = Candidate.DesiredLOD; LOD < Candidate.CoarsestLOD; ++LOD)
			{
				// Cost 0: the LOD has no table.
				if (Candidate.CostByLOD[LOD] == 0)
				{
					continue;
				}

				const uint64 ExtraCost = Candidate.CostByLOD[LOD] > CoverageCost ? Candidate.CostByLOD[LOD] - CoverageCost : 0;

				if (UsedBytes + ExtraCost <= BudgetBytes)
				{
					OutLODs[Index] = LOD;
					UsedBytes += ExtraCost;
					break;
				}
			}
		}

		return UsedBytes;
	}

	int32 SelectRayTracingRefitCandidates(TConstArrayView<FBuildSelectionInput> Inputs, TFunctionRef<bool(const FSlotRef&)> IsUpdatedThisFrame, FSlotRefArray& Out)
	{
		Out.Reset();
		int32 NumUpdated = 0;

		for (int32 LODTableIndex = 0; LODTableIndex < Inputs.Num(); ++LODTableIndex)
		{
			const FBuildSelectionInput& LODTable = Inputs[LODTableIndex];

			if (!LODTable.BuiltBits || !LODTable.bGatheredThisFrame)
			{
				continue;
			}

			for (TConstSetBitIterator<> It(*LODTable.BuiltBits); It; ++It)
			{
				const FSlotRef Ref{ LODTableIndex, uint32(It.GetIndex()) };

				if (IsUpdatedThisFrame(Ref))
				{
					++NumUpdated;
				}
				else
				{
					Out.Add(Ref);
				}
			}
		}

		return NumUpdated;
	}

	void MakeSkinDispatches(TConstArrayView<FSlotRef> Builds, TConstArrayView<FSlotRef> GrantedRefits, TFunctionRef<int32(const FSlotRef&)> GetPageIndex, FSlotRefArray& OutSlots, TArray<FSkinDispatch, SceneRenderingAllocator>& OutDispatches)
	{
		struct FKeyedSlot
		{
			FSlotRef Ref;
			int32 PageIndex;
		};

		TArray<FKeyedSlot, SceneRenderingAllocator> Keyed;
		Keyed.Reserve(Builds.Num() + GrantedRefits.Num());

		for (TConstArrayView<FSlotRef> Slots : { Builds, GrantedRefits })
		{
			for (const FSlotRef& Ref : Slots)
			{
				Keyed.Add({ Ref, GetPageIndex(Ref) });
			}
		}

		Algo::Sort(Keyed, [](const FKeyedSlot& A, const FKeyedSlot& B)
		{
			if (A.Ref.LODTableIndex != B.Ref.LODTableIndex)
			{
				return A.Ref.LODTableIndex < B.Ref.LODTableIndex;
			}
			return A.PageIndex != B.PageIndex ? A.PageIndex < B.PageIndex : A.Ref.Slot < B.Ref.Slot;
		});

		OutSlots.Reset(Keyed.Num());
		OutDispatches.Reset();

		for (const FKeyedSlot& Slot : Keyed)
		{
			if (OutDispatches.IsEmpty() || OutDispatches.Last().LODTableIndex != Slot.Ref.LODTableIndex || OutDispatches.Last().PageIndex != Slot.PageIndex)
			{
				OutDispatches.Add({ Slot.Ref.LODTableIndex, Slot.PageIndex, OutSlots.Num(), 0 });
			}

			OutSlots.Add(Slot.Ref);
			++OutDispatches.Last().NumSlots;
		}
	}
}
