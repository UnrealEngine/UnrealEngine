// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "ConvexVolume.h"
#include "SkinningCacheDefinitions.h"
#include "Skinning/SkinningCacheStorage.h"

class FSkeletalMeshRenderData;

/** Value types and utilities the skinning cache's plan, records and tests share. */
namespace UE::SkinningCache
{
	/** The indices of a bit array's set bits: for (const uint32 Slot : EnumerateSetBits(Bits)). */
	template <typename AllocatorType>
	class TSetBitRange
	{
	public:
		struct FEnd
		{
		};

		class FIterator
		{
		public:
			explicit FIterator(const TBitArray<AllocatorType>& Bits)
				: It(Bits)
			{
			}

			uint32 operator*() const
			{
				return uint32(It.GetIndex());
			}

			FIterator& operator++()
			{
				++It;
				return *this;
			}

			bool operator!=(FEnd) const
			{
				return bool(It);
			}

		private:
			TConstSetBitIterator<AllocatorType> It;
		};

		explicit TSetBitRange(const TBitArray<AllocatorType>& InBits)
			: Bits(InBits)
		{
		}

		FIterator begin() const
		{
			return FIterator(Bits);
		}

		FEnd end() const
		{
			return FEnd();
		}

	private:
		const TBitArray<AllocatorType>& Bits;
	};

	template <typename AllocatorType>
	TSetBitRange<AllocatorType> EnumerateSetBits(const TBitArray<AllocatorType>& Bits)
	{
		return TSetBitRange<AllocatorType>(Bits);
	}

	template <typename AllocatorType>
	void EnumerateSetBits(TBitArray<AllocatorType>&& Bits) = delete;

	template <typename AllocatorType>
	void EnumerateSetBits(const TBitArray<AllocatorType>&& Bits) = delete;

	/** Inclusive range of LOD indices (lower index = more detail). */
	struct FLODRange
	{
		int8 Min = 0;
		int8 Max = 0;

		int32 Clamp(int32 LODIndex) const
		{
			return FMath::Clamp(LODIndex, int32(Min), int32(Max));
		}
	};

	struct FSlotRef
	{
		int32 LODTableIndex = INDEX_NONE;
		uint32 Slot = 0;
	};

	/** What a removed primitive and a new registration must share for the registration to take the removed primitive's entries over. */
	struct FHandOffKey
	{
		/** For a registration: the mesh object it replaces. */
		const void* MeshObject = nullptr;
		const void* RenderData = nullptr;
		uint32 NumSlots = 0;
		uint8 Use = 0;
		bool bRequired = false;
		bool bReportsActiveSlots = false;
	};

	/** The registration replaces the removed primitive's mesh object, with the same render data, slot count and cache use. */
	bool CanHandOff(const FHandOffKey& Removed, const FHandOffKey& Registered);

	/** Whether a slot's BLAS can be traced, and its build progress. */
	enum class EBLASState : uint8
	{
		None,
		Unbuilt,
		/** Selected for this frame's initial builds (never skipped): traced from this frame. */
		Pending,
		Built,
	};

	inline bool IsTraceable(EBLASState State)
	{
		return State == EBLASState::Built || State == EBLASState::Pending;
	}
}

/** Sizes of cache entries and encodings of skin records and ray tracing user data. */
namespace UE::SkinningCache::Layout
{
	inline uint64 PackSlotRef(const FSlotRef& Ref)
	{
		return (uint64(uint32(Ref.LODTableIndex)) << 32) | Ref.Slot;
	}

	inline FSlotRef UnpackSlotRef(uint64 UserData)
	{
		return { .LODTableIndex = int32(uint32(UserData >> 32)), .Slot = uint32(UserData) };
	}

	static_assert(FStorage::Alignment == SKINNING_CACHE_ENTRY_ALIGNMENT, "The cached vertex factory locates previous positions with SKINNING_CACHE_ENTRY_ALIGNMENT.");
	static_assert(SKINNING_CACHE_PREVIOUS_POSITION_BYTES == sizeof(FVector3f), "Previous positions are FVector3f.");

	inline uint32 GetCurrentPoseBytes(uint32 NumVertices)
	{
		return Align(NumVertices * uint32(SKINNING_CACHE_VERTEX_BYTES), FStorage::Alignment);
	}

	/** Raster entries hold the current pose, then the previous positions. */
	inline uint32 GetRasterEntryBytes(uint32 NumVertices)
	{
		return GetCurrentPoseBytes(NumVertices) + Align(NumVertices * uint32(SKINNING_CACHE_PREVIOUS_POSITION_BYTES), FStorage::Alignment);
	}

	/** SKINNING_CACHE_RECORD_* flags of an entry's skin record: copy forward when skinned by the previous plan, else no motion. */
	uint32 GetSkinRecordFlags(bool bHasPreviousPositions, bool bWasSkinnedLastPlan);
}

/** Instance bounds measured against the views the frame selects for: screen sizes and visibility. */
namespace UE::SkinningCache::Views
{
	struct FViewSnapshot
	{
		FMatrix ViewToClip = FMatrix::Identity;
		FVector ViewOrigin = FVector::ZeroVector;
		FConvexVolume Frustum;
		bool bRayTraced = false;
		bool bSelectsLOD = true;
	};

	struct FScreenRadii
	{
		float LOD = 0.0f;
		float RayTracing = 0.0f;
	};

	struct FInstanceLODSphere
	{
		FVector Center = FVector::ZeroVector;
		float Radius = 0.0f;
	};

	/** LOD: largest scaled screen radius squared over LOD-selecting views (MAX_flt when a view doesn't select LODs). RayTracing: over ray traced views. */
	FScreenRadii ComputeScreenRadii(const FVector& Center, float Radius, TConstArrayView<FViewSnapshot> Views, float LODRadiusScale);

	/**
	 * Whether an instance can be drawn by a view: inside a view frustum, or (ray traced views) within RayTracingRadius of the view origin,
	 * where ray traced reflections and shadows can see instances outside the frustum.
	 */
	bool IsInstanceInViews(const FVector& Center, float Radius, TConstArrayView<FViewSnapshot> Views, float RayTracingRadius);

	/** Center of the instance's local box in world space and the length of its scaled extent, which does not change with rotation. */
	FInstanceLODSphere MakeInstanceLODSphere(const FMatrix& InstanceToWorld, const FVector3f& LocalCenter, const FVector3f& LocalExtent);
}

/** LOD decisions: raster LOD per instance, ray tracing LOD per slot, the traced LOD during a hand-off, and table lookup. */
namespace UE::SkinningCache::LODSelection
{
	struct FRasterLODRules
	{
		TConstArrayView<float> ScreenSizes;
		TConstArrayView<float> Hysteresis;
		int32 LODBias = 0;
		int32 MinLOD = 0;
		int32 MaxLOD = 0;
	};

	/** The first LOD whose screen size ScreenRadiusSquared reaches, moving finer than CurrentLOD only past the hysteresis band. */
	int32 SelectScreenSizeLOD(float ScreenRadiusSquared, TConstArrayView<float> ScreenSizes, TConstArrayView<float> Hysteresis, int32 CurrentLOD);

	/**
	 * The first LOD whose screen size the instance's screen size reaches (moving finer than CurrentLOD only past the hysteresis band;
	 * INDEX_NONE: no current LOD), plus the bias, clamped to [MinLOD, MaxLOD].
	 */
	int32 SelectRasterLOD(float ScreenRadiusSquared, const FRasterLODRules& Rules, int32 CurrentLOD);

	/** LOD plus a positive ray tracing bias, at least RayTracingMinLOD, clamped to [MinLOD, coarsest]. */
	int32 SelectRayTracingLOD(int32 LOD, int32 GlobalLODBias, int32 RayTracingMinLOD, int32 MinLOD, int32 NumLODs);

	bool ShouldKeepOlderLOD(int32 AdmittedLOD, EBLASState AdmittedState, int32 TracedLOD, int32 MinLOD);

	/** The LOD a ray traced slot traces: its kept older LOD while that is traceable, else the admitted LOD if traceable, else none. */
	int32 SelectTracedLOD(int32 AdmittedLOD, EBLASState AdmittedState, int32 TracedLOD, EBLASState TracedState, int32 MinLOD);

	/** The last LOD with vertices (coarser LODs of the render data may be stripped), else 0. */
	int32 GetMaxLOD(const FSkeletalMeshRenderData& RenderData);

	int32 GetFirstStreamedLOD(const FSkeletalMeshRenderData& RenderData);

	/** Bounded resident LOD range based strictly on currently resident render data. */
	FLODRange GetResidentLODRange(const FSkeletalMeshRenderData& RenderData, int32 MaxLOD);

	/** Computes the valid selectable LOD range bounded by streaming residency and asset/component MinLOD. */
	FLODRange GetSelectableLODRange(int32 MeshObjectMinLOD, const FSkeletalMeshRenderData& RenderData, int32 MaxLOD);

	/**
	 * The LOD table an instance at LODIndex reads: its own LOD's (INDEX_NONE without one: the instance draws the reference pose). Another
	 * LOD's entry has another vertex layout.
	 */
	int32 FindLODTableIndex(TConstArrayView<int32> LODTablesByLOD, int32 LODIndex);
}

/** Admission under the raster and ray tracing budgets, and the initial BLAS builds of a frame. */
namespace UE::SkinningCache::Budget
{
	struct FBuildSelectionInput
	{
		const TBitArray<>* UnbuiltSlots = nullptr;
		TConstArrayView<float> SlotPriorities;
		uint32 NumTrianglesPerSlot = 0;
		/** Builds ignore the triangle cap. */
		bool bIsUncapped = false;
	};

	struct FRayTracingCandidate
	{
		TConstArrayView<uint64> CostByLOD;
		float Priority = 0.0f;
		int32 DesiredLOD = 0;
		int32 MaxLOD = 0;
	};

	/** At least one slot while any is waiting, whatever TriangleCap (0 = unlimited). */
	void SelectRayTracingInitialBuilds(TConstArrayView<FBuildSelectionInput> Inputs, uint64 TriangleCap, TArray<FSlotRef>& OutSlots);

	struct FRasterEntryCandidate
	{
		float Priority = 0.0f;
		uint32 Size = 0;
		uint32 Slot = 0;
		uint16 LODIndex = 0;
	};

	/** Sorts candidates by priority (largest first) and returns how many of the first fit in AvailableSize. */
	int32 SelectRasterEntries(TArrayView<FRasterEntryCandidate> Candidates, uint64 AvailableSize);

	uint64 AdmitRayTracingSlots(
		TConstArrayView<FRayTracingCandidate> Candidates,
		uint64 BudgetBytes,
		TArrayView<int32> OutLODs);
}
