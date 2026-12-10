// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Skinning/SkinningCache.h"

namespace UE::SkinningCache
{
	struct FLODDemand
	{
		TBitArray<SceneRenderingBitArrayAllocator> RasterSlots;
		/** Entries whose pose changed: a single mesh's bone update. Skinned in every plan. */
		TBitArray<SceneRenderingBitArrayAllocator> PoseChangedSlots;
		/** Entries that animate without a pose update: visible instances and ray traced slots. Skinned once per frame. */
		TBitArray<SceneRenderingBitArrayAllocator> AnimatedSlots;
		TBitArray<SceneRenderingBitArrayAllocator> RayTraceSlots;
		/** A topology or deformation change requires built BLASes to rebuild rather than refit. */
		bool bRequiresBLASRebuild = false;
	};

	struct FPrimitiveDemand
	{
		uint64 RequestedRasterBytes = 0;
		uint32 FirstRayTracingSlot = 0;
		Budget::ERasterAdmission Admission = Budget::ERasterAdmission::None;
		bool bHasInstances = false;
		bool bIsRasterEligible = true;
		bool bIsMissingRasterEntries = false;
	};

#if RHI_RAYTRACING
	/**
	 * Per ray traced slot: its largest instance screen radius in a ray traced view, its instances' finest raster LOD (MAX_int8
	 * without instances), and the LOD the budget admits.
	 */
	struct FRayTracingSlotDemand
	{
		TArrayView<float> Priorities;
		TArrayView<int8> FinestRasterLODs;
		TArrayView<int8> AdmittedLODs;
	};
#endif

	/** A plan's demand, per primitive and per LOD a phase wrote (in first-write order; LODs no instance uses and holding no entries have none, except on compaction plans). */
	class FPlanDemand
	{
	public:
		FPlanDemand(int32 NumLODs, int32 MaxLODHandle, int32 MaxPrimitiveHandle)
		{
			ReserveLODs(NumLODs, MaxLODHandle);
			Primitives.SetNum(MaxPrimitiveHandle);
		}

		/** Covers LODs added since: call before adding demand for them, while no LOD demand reference is held. */
		void ReserveLODs(int32 NumLODs, int32 MaxLODHandle)
		{
			if (NumLODs > LODDemands.Max())
			{
				LODDemands.Reserve(FMath::Max(NumLODs, 2 * LODDemands.Max()));
			}

			while (LODDemandIndices.Num() < MaxLODHandle)
			{
				LODDemandIndices.Add(INDEX_NONE);
			}
		}

		FPrimitiveDemand& GetPrimitive(int32 PrimitiveHandle)
		{
			return Primitives[PrimitiveHandle];
		}

		FLODDemand* FindLOD(int32 LODHandle)
		{
			const int32 LODDemandIndex = LODDemandIndices[LODHandle];
			return (LODDemandIndex != INDEX_NONE) ? &LODDemands[LODDemandIndex] : nullptr;
		}

		/** References stay valid while other LODs are added (reserved for every LOD). */
		FLODDemand& FindOrAddLOD(const FPrimitiveLOD& LOD)
		{
			int32& LODDemandIndex = LODDemandIndices[LOD.Handle];
			if (LODDemandIndex != INDEX_NONE)
			{
				return LODDemands[LODDemandIndex];
			}

			check(LODDemands.Num() < LODDemands.Max());
			LODDemandIndex = LODDemands.Num();

			FLODDemand& LODDemand = LODDemands.AddDefaulted_GetRef();

			const int32 NumSlots = int32(LOD.Entries.GetNumSlots());
			const bool bDemanded = false;
			LODDemand.RasterSlots.Init(bDemanded, NumSlots);
			LODDemand.PoseChangedSlots.Init(bDemanded, NumSlots);
			LODDemand.AnimatedSlots.Init(bDemanded, NumSlots);
			LODDemand.RayTraceSlots.Init(bDemanded, NumSlots);
			return LODDemand;
		}

		void ClearRaster(FPrimitiveLODs PrimitiveLODs)
		{
			for (FPrimitiveLOD& LOD : PrimitiveLODs)
			{
				FLODDemand* LODDemand = FindLOD(LOD.Handle);
				if (!LODDemand)
				{
					continue;
				}

				const bool bDemanded = false;
				LODDemand->RasterSlots.SetRange(0, LODDemand->RasterSlots.Num(), bDemanded);
			}
		}

#if RHI_RAYTRACING
		FRayTracingSlotDemand AddRayTracingSlots(const FPrimitive& Primitive)
		{
			Primitives[Primitive.Handle].FirstRayTracingSlot = uint32(RayTracingSlotPriorities.Num());
			RayTracingSlotPriorities.AddZeroed(Primitive.NumSlots);
			RayTracingSlotFinestRasterLODs.AddUninitialized(Primitive.NumSlots);
			RayTracingSlotAdmittedLODs.AddUninitialized(Primitive.NumSlots);
			MaxRayTracingCosts += Primitive.NumSlots * uint32(Primitive.MaxLOD + 1);

			const FRayTracingSlotDemand SlotDemand = GetRayTracingSlots(Primitive);
			for (int8& SlotRasterLOD : SlotDemand.FinestRasterLODs)
			{
				SlotRasterLOD = MAX_int8;
			}

			for (int8& SlotAdmittedLOD : SlotDemand.AdmittedLODs)
			{
				SlotAdmittedLOD = INDEX_NONE;
			}

			return SlotDemand;
		}

		/** Valid until the next AddRayTracingSlots. */
		FRayTracingSlotDemand GetRayTracingSlots(const FPrimitive& Primitive)
		{
			const int32 FirstSlot = int32(Primitives[Primitive.Handle].FirstRayTracingSlot);
			const int32 NumSlots = int32(Primitive.NumSlots);

			FRayTracingSlotDemand SlotDemand;
			SlotDemand.Priorities = MakeArrayView(RayTracingSlotPriorities).Slice(FirstSlot, NumSlots);
			SlotDemand.FinestRasterLODs = MakeArrayView(RayTracingSlotFinestRasterLODs).Slice(FirstSlot, NumSlots);
			SlotDemand.AdmittedLODs = MakeArrayView(RayTracingSlotAdmittedLODs).Slice(FirstSlot, NumSlots);
			return SlotDemand;
		}

		/** Admitted LODs of every ray traced slot, indexed by FirstRayTracingSlot + slot. */
		TArrayView<int8> GetRayTracingSlotAdmittedLODs()
		{
			return RayTracingSlotAdmittedLODs;
		}

		/** Upper bound of the per-LOD costs of all ray tracing candidates (every slot of every ray traced primitive). */
		uint32 GetMaxRayTracingCosts() const
		{
			return MaxRayTracingCosts;
		}

		int32 GetNumRayTracingSlots() const
		{
			return RayTracingSlotPriorities.Num();
		}
#endif

	private:
		TArray<FLODDemand, SceneRenderingAllocator> LODDemands;
		TArray<int32, SceneRenderingAllocator> LODDemandIndices;
		TArray<FPrimitiveDemand, SceneRenderingAllocator> Primitives;
#if RHI_RAYTRACING
		TArray<float, SceneRenderingAllocator> RayTracingSlotPriorities;
		TArray<int8, SceneRenderingAllocator> RayTracingSlotFinestRasterLODs;
		TArray<int8, SceneRenderingAllocator> RayTracingSlotAdmittedLODs;
		uint32 MaxRayTracingCosts = 0;
#endif
	};
}
