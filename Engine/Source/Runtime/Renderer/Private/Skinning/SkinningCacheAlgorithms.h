// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BoneIndices.h"
#include "Containers/BitArray.h"
#include "RHIUtilities.h"
#include "SceneRenderingAllocator.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningDefinitions.h"
#include "Skinning/SkinningCacheSkinPass.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningCacheTypes.h"

enum class EBoneTransformStorageMode : uint8;
enum class ESkinningCacheEligibility : uint8;

class FSkeletalMeshObject;
struct FSkelMeshRenderSection;
class FSkeletalMeshRenderData;

/** Value types and utilities the skinning cache's plan and tests share. */
namespace UE::SkinningCache
{
	class FSkinnedRayTracingGeometry;
	struct FPrimitive;

	enum class EPoseUpdate : uint8
	{
		None,
		Changed,
		/** The pose's source was replaced: entries skin again, and an entry skinned earlier this frame keeps its previous pose. */
		Replaced,
		ResetsHistory,
	};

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
		FPrimitive* Primitive = nullptr;
		uint32 Slot = 0;
	};

	struct FHandOffKey
	{
		const void* MeshObject = nullptr;
		const void* RenderData = nullptr;
		uint32 NumSlots = 0;
		uint8 Use = 0;
		bool bIsRequired = false;
		bool bHasActiveSlotProvider = false;
		bool bHasWPO = false;
	};

	/** What the scene knows about a primitive when it registers with the cache. */
	struct FPrimitiveDescInputs
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshObject* PreviousMeshObject = nullptr;

		uint32 NumUniqueAnimations = 0;
		uint16 RasterLODMask = MAX_uint16;
		EMeshKind MeshKind = EMeshKind::Instanced;
		ERasterMode RasterMode = ERasterMode::Inline;
		ESkinningCacheEligibility Eligibility = {};

		bool bIsBatched = false;
		bool bIsRequired = false;
		bool bHasActiveSlotProvider = false;
		bool bUsesWorldPositionOffset = false;
	};

	/** The cache's view of a primitive. bHasWPO only for single meshes ray traced from the cache. */
	FPrimitiveDesc MakePrimitiveDesc(const FPrimitiveDescInputs& Inputs);

	/** Whether a primitive's LODs bind their entries as vertex streams. */
	bool HasVertexStreams(EMeshKind MeshKind, EUse Use, bool bHasWPO);

	/** The registration replaces the removed primitive's mesh object, with the same render data, slot count, cache use and world position offsets. */
	bool CanHandOff(const FHandOffKey& Removed, const FHandOffKey& Registered);

	/**
	 * The pose update of a single mesh whose previous selection saw SelectedRevision, unset when Pose is new since that selection
	 * (Replaced). More than one bone update since then resets history: the cache's previous pose is older than the previous bones.
	 */
	EPoseUpdate GetSingleMeshPoseUpdate(const TOptional<uint32>& SelectedRevision, const FSingleMeshPose& Pose);

	struct FBoneUpdate
	{
		/**
		 * Identifies the skinned result. An update with the same key as the pose skins nothing new and is skipped.
		 * Unset when the result can change without new bones, so every update skins.
		 */
		TOptional<FPoseKey> PoseKey;

		/**
		 * The bones have no valid previous frame (teleport, restart).
		 * The update always advances the pose, even under the same key,
		 * and the previous pose is rebuilt from the current bones, so it shows no motion.
		 */
		bool bResetsHistory = false;
	};

	/**
	 * The pose key of a bone update, set once its bone transform revision and LOD identify the skinned vertices. The update has bones,
	 * can't deform without them (cloth or weighted morph targets), and renders after the frame that computed its bones,
	 * which can recompute them under one revision. A LOD change alters the transforms of bones that LOD removed.
	 */
	inline TOptional<FPoseKey> GetPoseKey(uint32 BoneTransformRevision, int32 LODIndex, uint32 BoneTransformFrame, uint32 RenderFrame, bool bHasBoneTransforms, bool bCanDeformWithoutBones)
	{
		const bool bIsAfterBoneTransformFrame = (BoneTransformFrame != RenderFrame);
		const bool bIdentifiesVertices = bHasBoneTransforms && bIsAfterBoneTransformFrame && !bCanDeformWithoutBones;
		if (!bIdentifiesVertices)
		{
			return {};
		}

		return FPoseKey{ .BoneTransformRevision = BoneTransformRevision, .LODIndex = LODIndex };
	}

	/** Advances the pose revision for a bone update, unless the update repeats the pose's key without resetting history. */
	void AdvanceSingleMeshPose(FSingleMeshPose& Pose, const FBoneUpdate& Update);

	struct FBoneLayout
	{
		TArray<FSkinSpan> Spans;
		TArray<FBoneIndexType> BoneMap;
	};

	/**
	 * Spans covering each drawn section (the whole LOD when UnifiedBoneMap is set), none longer than MaxSpanVertices,
	 * and the skeleton bone of each bone transform the spans index.
	 */
	FBoneLayout MakeBoneLayout(TConstArrayView<FSkelMeshRenderSection> Sections, TConstArrayView<FBoneIndexType> UnifiedBoneMap, uint32 NumVertices, uint32 MaxSpanVertices);

	/**
	 * Whether an entry's bone transforms must be gathered through its LOD's bone map because the scene's transforms aren't laid out for it:
	 * single meshes whose transforms are stored by skeleton bone, or whose entry is at another LOD than the pose. Instanced meshes never.
	 */
	bool IsBoneMapGatherRequired(EMeshKind MeshKind, EBoneTransformStorageMode StorageMode, int32 EntryLODIndex, int32 PoseLODIndex);

	/** A single mesh's current transforms by skeleton bone: its ray tracing transforms when it has them, else the transforms of its pose LOD. */
	TConstArrayView<FMatrix44f> GetSkeletonBoneTransforms(const FSkeletalMeshObject& MeshObject);

	/** Appends Transforms (by skeleton bone) in BoneMap order, identity for bones Transforms lacks. Returns the index of the first appended transform. */
	uint32 GatherBoneTransforms(TArray<FCompressedBoneTransform, SceneRenderingAllocator>& OutTransforms, TConstArrayView<FBoneIndexType> BoneMap, TConstArrayView<FMatrix44f> Transforms);

	enum class EBLASState : uint8
	{
		Unbuilt,
		Pending,
		Built,
	};

	/**
	 * A slot's BLAS at LODIndex: built over the entry's block at EntryOffset, its current pose at VertexOffset.
	 * With world position offsets (bHasWPO), built from EvaluatedVertexBuffer instead and Built once its geometry exists.
	 */
	struct FRayTracingSlot
	{
		static constexpr uint32 NeverBuilt = MAX_uint32;

		bool IsRayTraceable() const
		{
			return Geometry && (State == EBLASState::Built || State == EBLASState::Pending);
		}

		bool HasBuild() const
		{
			return LastBuildVertexOffset != NeverBuilt;
		}

		TUniquePtr<FSkinnedRayTracingGeometry> Geometry;
		TUniquePtr<FRWBuffer> EvaluatedVertexBuffer;
		uint32 EntryOffset = 0;
		uint32 VertexOffset = 0;
		uint32 LastBuildVertexOffset = NeverBuilt;
		uint32 SegmentsGeneration = 0;
		int8 LODIndex = INDEX_NONE;
		EBLASState State = EBLASState::Unbuilt;
		bool bIsBuildRequired = false;
	};

	enum class EBLASAction : uint8
	{
		Keep,
		Release,
		Create,
		Recreate,
		/** Recreate, and build this frame regardless of the initial build cap. */
		RecreateRequired,

		Rebuild,
	};

	struct FBLASActionInputs
	{
		int32 RayTracedLOD = INDEX_NONE;
		uint32 SegmentsGeneration = 0;

		/** The slot's geometry was evicted, or re-created without a build. */
		bool bHasLostBuild = false;

		/** The BLAS is built from positions with material world position offsets, not from the entry. */
		bool bHasWPO = false;
	};

	/**
	 * Released when the slot is no longer ray traced from an entry, created for a ray traced entry without one, recreated when the
	 * slot is ray traced at another LOD or its geometry lost its build, rebuilt when the entry moved to another block (hit shading would
	 * read the freed block). A flipped current pose half keeps the BLAS: refits read it.
	 * With world position offsets (bHasWPO) the BLAS doesn't read the entry, so entry moves and lost builds keep it.
	 * A geometry of an older SegmentsGeneration is recreated, with a required build when the slot had a skinned BLAS.
	 * Entry is the slot's entry at Inputs.RayTracedLOD, null when not ray traced.
	 */
	inline EBLASAction SelectBLASAction(const FRayTracingSlot& Slot, const FSlotEntries::FEntry* Entry, const FBLASActionInputs& Inputs)
	{
		const bool bIsRayTraced = Entry && Entry->IsAllocated();
		const bool bHasGeometry = Slot.Geometry.IsValid();

		if (!bIsRayTraced)
		{
			return bHasGeometry ? EBLASAction::Release : EBLASAction::Keep;
		}

		if (!bHasGeometry)
		{
			return EBLASAction::Create;
		}

		const bool bReadsEntry = !Inputs.bHasWPO;
		if ((Inputs.bHasLostBuild && bReadsEntry) || (Slot.LODIndex != Inputs.RayTracedLOD))
		{
			return EBLASAction::Recreate;
		}

		if (Slot.SegmentsGeneration != Inputs.SegmentsGeneration)
		{
			const bool bKeepsSkinnedBLAS = Slot.IsRayTraceable() || Slot.HasBuild() || Slot.bIsBuildRequired;
			return bKeepsSkinnedBLAS ? EBLASAction::RecreateRequired : EBLASAction::Recreate;
		}

		const bool bHasEntryMoved = (Slot.EntryOffset != Entry->Block.Offset);
		return (bHasEntryMoved && bReadsEntry) ? EBLASAction::Rebuild : EBLASAction::Keep;
	}

	/** Slots whose geometry was built keep a skinned BLAS: only geometries never built wait for the initial build cap. */
	inline bool IsInitialBuildRequired(EBLASAction Action, const FRayTracingSlot& Slot)
	{
		return (Action == EBLASAction::RecreateRequired) || Slot.bIsBuildRequired || ((Action == EBLASAction::Keep || Action == EBLASAction::Rebuild) && Slot.HasBuild());
	}
}

/** Sizes of cache entries and encodings of slot writes. */
namespace UE::SkinningCache::Layout
{
	inline uint32 GetNumPoseViewVertices(uint32 NumPoseBytes)
	{
		return FMath::DivideAndRoundUp(NumPoseBytes, uint32(SKINNING_CACHE_NUM_POSITION_BYTES));
	}

	/** Byte offset of the entry's current pose (entries holding one pose keep current half 0). */
	inline uint32 GetCurrentPoseOffset(const FSlotEntries::FEntry& Entry, uint32 NumPoseBytes)
	{
		return Entry.Block.Offset + Entry.CurrentPoseHalf * NumPoseBytes;
	}

	/** One entry of one slot the skin pass skins or holds. */
	struct FSlotWrite
	{
		uint32 Slot = 0;
		uint32 Flags = 0;
		uint32 EntryOffset = 0;
		uint32 PrimitiveIndex = 0;
		uint32 MorphDeltaOffset = SKINNING_CACHE_NO_MORPH_DELTAS;
		uint32 ClothSections = 0;
		uint32 PreviousMorphDeltaOffset = SKINNING_CACHE_NO_MORPH_DELTAS;
		uint32 BoneTransformOffset = SKINNING_CACHE_SCENE_BONE_TRANSFORMS;
		uint32 DynamicMeshBoundsSlot = SKINNING_NO_DYNAMIC_MESH_BOUNDS;
	};

	inline void AppendSlotWrite(TArray<uint32, SceneRenderingAllocator>& SlotWrites, const FSlotWrite& SlotWrite)
	{
		SlotWrites.Add(SlotWrite.Slot | SlotWrite.Flags);
		SlotWrites.Add(SlotWrite.EntryOffset / sizeof(uint32));
		SlotWrites.Add(SlotWrite.PrimitiveIndex);
		SlotWrites.Add(SlotWrite.MorphDeltaOffset);
		SlotWrites.Add(SlotWrite.ClothSections);
		SlotWrites.Add(SlotWrite.PreviousMorphDeltaOffset);
		SlotWrites.Add(SlotWrite.BoneTransformOffset);
		SlotWrites.Add(SlotWrite.DynamicMeshBoundsSlot);
	}

	inline FSlotWrite GetSlotWrite(TConstArrayView<uint32> SlotWrites, uint32 SlotWriteIndex)
	{
		const uint32 FirstWord = SlotWriteIndex * SKINNING_CACHE_NUM_SLOT_WRITE_WORDS;
		const uint32 SlotAndFlags = SlotWrites[FirstWord + 0];

		return
		{
			  .Slot = SlotAndFlags & SKINNING_CACHE_SLOT_WRITE_SLOT_MASK
			, .Flags = SlotAndFlags & ~SKINNING_CACHE_SLOT_WRITE_SLOT_MASK
			, .EntryOffset = SlotWrites[FirstWord + 1] * uint32(sizeof(uint32))
			, .PrimitiveIndex = SlotWrites[FirstWord + 2]
			, .MorphDeltaOffset = SlotWrites[FirstWord + 3]
			, .ClothSections = SlotWrites[FirstWord + 4]
			, .PreviousMorphDeltaOffset = SlotWrites[FirstWord + 5]
			, .BoneTransformOffset = SlotWrites[FirstWord + 6]
			, .DynamicMeshBoundsSlot = SlotWrites[FirstWord + 7]
		};
	}

	inline uint32 GetNumSlotWrites(TConstArrayView<uint32> SlotWrites)
	{
		return uint32(SlotWrites.Num()) / SKINNING_CACHE_NUM_SLOT_WRITE_WORDS;
	}

	/** A slot's write this plan: none, a skin, or a hold (the current pose copied over the previous one, no skin). */
	enum class ESlotWriteAction : uint8
	{
		None,
		Skin,
		Hold,
	};

	/** What a slot's write does this plan, and the entry's state after it. */
	struct FSlotWriteDecision
	{
		uint32 SlotWriteFlags = 0;

		uint8 CurrentPoseHalf = 0;
		ESlotWriteAction Action = ESlotWriteAction::None;
		bool bWasSkinnedLastPlan = false;
		bool bIsRepeatedSkin = false;
	};

	/**
	 * Entries with previous positions hold two poses and alternate the current one. A skin writes the other half, so the old current
	 * pose becomes the previous one, except a later plan's skin of an entry the frame planned without skinning: it replaces the current
	 * pose, as the other half already holds the previous frame's (a held pose's copy, or the previous pose of a forgotten skin). The
	 * first plan of a frame is per entry. Restarting history (no pose yet, or a history reset) also skins the previous pose into the old
	 * half. The first frame without a skin copies the current half over the other one in its first plan, so a held pose has no motion;
	 * later plans of a frame keep its poses. Animated entries skin once per frame, and again when the pose was updated. Entries without previous
	 * positions hold one pose, skinned in place. A later plan skinning an entry the frame already skinned is a repeated skin, unless
	 * the pose was updated since.
	 */
	struct FSlotWriteInputs
	{
		bool bHasPreviousPositions = false;
		bool bHasPoseChanged = false;
		bool bIsAnimated = false;
		bool bIsFirstPlanOfFrame = false;
		EPoseUpdate PoseUpdate = EPoseUpdate::None;
	};

	FSlotWriteDecision SelectSlotWrite(const FSlotEntries::FEntry& Entry, const FSlotWriteInputs& Inputs);


	/** The instance state payload for an entry with a previous pose: its offset in SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES units and its current half, or no entry. */
	uint32 GetInstanceStateEntryBits(const FSlotEntries::FEntry& Entry);
}

/** Instance bounds measured against the views the frame selects for: screen sizes and visibility. */
namespace UE::SkinningCache::Views
{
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

/** LOD decisions: raster LOD per instance, ray tracing LOD per slot, the ray traced LOD during a hand-off, and LOD lookup. */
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

	int32 GetFirstStreamedLOD(const FSkeletalMeshRenderData& RenderData);

	/** Bounded resident LOD range based strictly on currently resident render data. */
	FLODRange GetResidentLODRange(const FSkeletalMeshRenderData& RenderData, int32 MaxLOD);

	/** Computes the valid selectable LOD range bounded by streaming residency and asset/component MinLOD. */
	FLODRange GetSelectableLODRange(int32 MeshObjectMinLOD, const FSkeletalMeshRenderData& RenderData, int32 MaxLOD);

	/**
	 * The LOD handle an instance at LODIndex reads: its own LOD's (INDEX_NONE without one: the instance draws the reference pose). Another
	 * LOD's entry has another vertex layout.
	 */
	int32 FindLODHandle(TConstArrayView<int32> LODHandles, int32 LODIndex);
}

/** Admission under the raster and ray tracing budgets, and the initial BLAS builds of a frame. */
namespace UE::SkinningCache::Budget
{
	inline uint64 GetBudgetBytes(int32 BudgetMB)
	{
		return uint64(FMath::Max(BudgetMB, 0)) << 20;
	}

	struct FRayTracingBuildCandidate
	{
		FSlotRef Ref;
		float Priority = 0.0f;
		uint32 NumTriangles = 0;
		bool bIsRequired = false;
	};

	struct FRayTracingSlotCandidate
	{
		TConstArrayView<uint64> CostByLOD;
		float Priority = 0.0f;
		int32 DesiredLOD = 0;
		int32 MaxLOD = 0;
		int32 CurrentLOD = INDEX_NONE;

		bool HasCurrentLOD() const
		{
			return CurrentLOD != INDEX_NONE;
		}
	};

	/** Required slots, then the highest priority first under TriangleCap (0 = unlimited); at least one slot while any is waiting. Returns the selected triangles. */
	uint64 SelectRayTracingInitialBuilds(TArrayView<FRayTracingBuildCandidate> Candidates, uint64 TriangleCap, TArray<FSlotRef>& OutSlots);

	/** How a primitive's raster entries enter the budget. */
	enum class ERasterAdmission : uint8
	{
		/** Nothing to admit: not drawn from the cache or no instances. */
		None,
		/** Optional and unable to draw from the cache. */
		Ineligible,
		/** Optional and over budget. */
		Rejected,
		/** Every requested entry is admitted: within budget, or required. */
		Cached
	};

	/** Admits primitives in budget order, each into what earlier ones left. */
	class FRasterBudget
	{
	public:
		explicit FRasterBudget(uint64 InBudgetBytes)
			: BudgetBytes(InBudgetBytes)
		{
		}

		/** Cached admissions charge RequestedBytes; required primitives are cached even over budget. */
		ERasterAdmission AdmitPrimitive(bool bIsRequired, bool bIsEligible, uint64 RequestedBytes);

		uint64 GetBudgetBytes() const
		{
			return BudgetBytes;
		}

		uint64 GetAdmittedBytes() const
		{
			return AdmittedBytes;
		}

	private:
		uint64 BudgetBytes = 0;
		uint64 AdmittedBytes = 0;
	};

	/** Required primitives always draw from the cache; others only once every admitted entry is allocated. */
	ERasterMode SelectRasterMode(bool bIsRequired, ERasterAdmission Admission, bool bHasAllRasterEntries);

	/** Candidates with a current LOD rank with their priority scaled by CurrentPriorityScale, so near ties keep their slots. */
	uint64 AdmitRayTracingSlots(
		TConstArrayView<FRayTracingSlotCandidate> Candidates,
		uint64 BudgetBytes,
		float CurrentPriorityScale,
		TArrayView<int32> OutLODs);
}

/** Slot write dispatches: slot writes of every primitive that read the same source with the same entry kind and bone transforms share one dispatch. */
namespace UE::SkinningCache::Dispatch
{
	/**
	 * Raster entries hold a current pose and previous positions; separate ray tracing entries hold a current pose only.
	 * Raster entries with recomputed tangents also recompute their tangents after skinning.
	 */
	enum class EEntryKind : uint8
	{
		Raster,
		RasterWithRecomputedTangents,
		RayTracing,
	};

	struct FSlotWriteRange
	{
		int32 SourceHandle = INDEX_NONE;
		uint32 FirstSlotWrite = 0;
		uint32 NumSlotWrites = 0;
		EEntryKind EntryKind = EEntryKind::Raster;
		EBoneTransformBuffer BoneTransformBuffer = EBoneTransformBuffer::Scene;
	};

	/**
	 * Reorders SlotWrites (SlotWriteWords uints each) so the ranges of one source handle, entry kind and bone transforms are contiguous,
	 * and returns one group per such key, in order of first appearance.
	 */
	void GroupSlotWriteRanges(
		TConstArrayView<FSlotWriteRange> Ranges,
		TArray<uint32, SceneRenderingAllocator>& SlotWrites,
		uint32 SlotWriteWords,
		TArray<FSlotWriteRange, SceneRenderingAllocator>& OutGroups);
}
