// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "SceneRenderingAllocator.h"

namespace UE::SkinningCache
{
	struct FSlotRef
	{
		int32 LODTableIndex = INDEX_NONE;
		uint32 Slot = 0;

		bool operator==(const FSlotRef& Other) const
		{
			return LODTableIndex == Other.LODTableIndex && Slot == Other.Slot;
		}
	};

	using FSlotRefArray = TArray<FSlotRef, SceneRenderingAllocator>;

	struct FBuildSelectionInput
	{
		const TBitArray<>* ActiveBits = nullptr;
		const TBitArray<>* BuiltBits = nullptr;
		const TArray<float>* SlotPriorities = nullptr;
		uint32 NumTrianglesPerSlot = 0;
		bool bGatheredThisFrame = false;
	};

	struct FSkinDispatch
	{
		int32 LODTableIndex = INDEX_NONE;
		int32 PageIndex = INDEX_NONE;
		int32 FirstSlot = 0;
		int32 NumSlots = 0;
	};

	struct FViewSnapshot
	{
		FMatrix ViewToClip = FMatrix::Identity;
		FVector ViewOrigin = FVector::ZeroVector;
		bool bRayTraced = false;
		bool bSelectsLOD = true;
	};

	struct FScreenRadii
	{
		float LOD = 0.0f;
		float RayTracing = 0.0f;
	};

	struct FRayTracingCandidate
	{
		TConstArrayView<uint64> CostByLOD;
		float Priority = 0.0f;
		int32 DesiredLOD = 0;
		int32 CoarsestLOD = 0;
		int32 ResidentLOD = INDEX_NONE;
	};

	inline uint64 PackSlotRef(const FSlotRef& Ref)
	{
		return (uint64(uint32(Ref.LODTableIndex)) << 32) | Ref.Slot;
	}

	inline FSlotRef UnpackSlotRef(uint64 UserData)
	{
		return { int32(uint32(UserData >> 32)), uint32(UserData) };
	}

	/** At least one slot while any is waiting, whatever TriangleCap (0 = unlimited). */
	void SelectRayTracingInitialBuilds(TConstArrayView<FBuildSelectionInput> Inputs, uint64 TriangleCap, TArray<FSlotRef>& OutSlots);

	/** Returns how many built slots were skipped because IsUpdatedThisFrame. */
	int32 SelectRayTracingRefitCandidates(TConstArrayView<FBuildSelectionInput> Inputs, TFunctionRef<bool(const FSlotRef&)> IsUpdatedThisFrame, FSlotRefArray& Out);

	/** LOD: largest scaled screen radius squared over LOD-selecting views (MAX_flt when a view doesn't select LODs). RayTracing: over ray traced views. */
	FScreenRadii ComputeScreenRadii(const FVector& Center, float Radius, TConstArrayView<FViewSnapshot> Views, float LODRadiusScale);
	int32 SelectScreenSizeLOD(float ScreenRadiusSquared, TConstArrayView<float> ScreenSizes, TConstArrayView<float> Hysteresis, int32 CurrentLOD);

	/** LOD plus a positive ray tracing bias, at least RayTracingMinLOD, clamped to [FirstResidentLOD, coarsest]. */
	int32 SelectRayTracingLOD(int32 LOD, int32 GlobalLODBias, int32 RayTracingMinLOD, int32 FirstResidentLOD, int32 NumLODs);

	/**
	 * Coverage at CoarsestLOD in priority order, then refinement toward DesiredLOD in priority order; resident candidates rank with
	 * Priority x (1 + ResidentMargin). BudgetBytes 0 admits every candidate at its DesiredLOD. OutLODs: INDEX_NONE = not admitted.
	 */
	uint64 AdmitRayTracingSlots(TConstArrayView<FRayTracingCandidate> Candidates, uint64 BudgetBytes, float ResidentMargin, TArrayView<int32> OutLODs);

	void MakeSkinDispatches(TConstArrayView<FSlotRef> Builds, TConstArrayView<FSlotRef> GrantedRefits, TFunctionRef<int32(const FSlotRef&)> GetPageIndex, FSlotRefArray& OutSlots, TArray<FSkinDispatch, SceneRenderingAllocator>& OutDispatches);

	/** At most one selection per frame is committed; an uncommitted selection (nothing built) is recomputed. */
	class FRayTracingInitialBuilds
	{
	public:
		void Select(TConstArrayView<FBuildSelectionInput> Inputs, uint64 TriangleCap, uint64 Frame)
		{
			Pending.Reset();

			if (Frame != LastCommitFrame)
			{
				UE::SkinningCache::SelectRayTracingInitialBuilds(Inputs, TriangleCap, Pending);
			}
		}

		TConstArrayView<FSlotRef> GetSlots() const
		{
			return Pending;
		}

		void Commit(uint64 Frame)
		{
			if (!Pending.IsEmpty())
			{
				LastCommitFrame = Frame;
			}

			Pending.Reset();
		}

		void RemoveSlots(int32 LODTableIndex, uint32 FirstSlot)
		{
			Pending.RemoveAll([LODTableIndex, FirstSlot](const FSlotRef& Ref)
			{
				return Ref.LODTableIndex == LODTableIndex && Ref.Slot >= FirstSlot;
			});
		}

	private:
		TArray<FSlotRef> Pending;
		uint64 LastCommitFrame = MAX_uint64;
	};
}
