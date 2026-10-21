// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "ConvexVolume.h"
#include "SceneRenderingAllocator.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"
#include "Skinning/SkinningCacheSkinPass.h"
#include "Skinning/SkinningCacheAlgorithms.h"
#include "Skinning/SkinningCacheRecomputeTangents.h"
#include "Skinning/SkinningCacheStorage.h"
#include "SkinningSceneExtensionInterface.h"
#include "Stats/Stats.h"
#if RHI_RAYTRACING
#include "LocalVertexFactory.h"
#include "Skinning/SkinningCacheRayTracingGeometry.h"
#endif

DECLARE_STATS_GROUP(TEXT("SkinningCache"), STATGROUP_SkinningCache, STATCAT_Advanced);
CSV_DECLARE_CATEGORY_EXTERN(SkinningRasterCache);
#if RHI_RAYTRACING
CSV_DECLARE_CATEGORY_EXTERN(SkinningCache);
#endif

namespace UE::SkinningCache
{
	enum class EUse : uint8
	{
		None = 0,
		Raster = 1 << 0,
		RayTracing = 1 << 1,
	};
	ENUM_CLASS_FLAGS(EUse);

	enum class EMeshKind : uint8
	{
		Instanced,
		Single,
	};

	struct FLODSourceKey
	{
		const FSkeletalMeshLODRenderData* LODRenderData = nullptr;
		const FRHIBuffer* SkinWeights = nullptr;

		bool operator==(const FLODSourceKey& Other) const = default;
	};

	inline uint32 GetTypeHash(const FLODSourceKey& Key)
	{
		return HashCombineFast(PointerHash(Key.LODRenderData), PointerHash(Key.SkinWeights));
	}

	FLODSourceKey MakeLODSourceKey(const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights);

	class FLODSources
	{
	public:
		int32 AddReference(const FLODSourceKey& Key);

		int32 Add(const FLODSourceKey& Key, FLODSource&& Source, RecomputeTangents::FSource&& RecomputeTangents);

		void Release(int32 Handle);

		const FLODSource& operator[](int32 Handle) const
		{
			return Entries[Handle].Source;
		}

		const FLODSourceKey& GetKey(int32 Handle) const
		{
			return Entries[Handle].Key;
		}

		const RecomputeTangents::FSource& GetRecomputeTangents(int32 Handle) const
		{
			return Entries[Handle].RecomputeTangents;
		}

		int32 Num() const
		{
			return Entries.Num();
		}

		int32 GetMaxIndex() const
		{
			return Entries.GetMaxIndex();
		}

	private:
		struct FEntry
		{
			FLODSource Source;
			RecomputeTangents::FSource RecomputeTangents;
			FLODSourceKey Key;
			uint32 NumReferences = 0;
		};

		TSparseArray<FEntry> Entries;
		TMap<FLODSourceKey, int32> Handles;
	};

	struct FPrimitiveDesc
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshObject* PreviousMeshObject = nullptr;

		uint32 NumSlots = 0;
		EUse Use = EUse::None;
		EMeshKind MeshKind = EMeshKind::Instanced;
		uint16 RasterLODMask = MAX_uint16;

		bool bRequired = false;
		bool bUseRasterSkinningCache = false;
		bool bReportsActiveSlots = false;
	};


	enum class EVisualizeMode : uint8
	{
		EntryState = 1,
		LOD = 2,
		RayTracingUse = 3,
	};

	struct FVisualizationDraw
	{
		const FSkeletalMeshLODRenderData* LODData = nullptr;
		int32 LODIndex = 0;
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
		RecomputeTangents::EMode RecomputeMode = RecomputeTangents::EMode::Off;
		TArray<UE::HLSL::FClothSectionHeader> ClothSections;
	};
}

/** The cache's registry records (persistent across frames). */
namespace UE::SkinningCache::Private
{
	void AddCacheOnScreenMessage();
	void RemoveCacheOnScreenMessage();

#if RHI_RAYTRACING
	struct FRayTracingSlotGeometry
	{
		int32 Geometry = INDEX_NONE;
		uint32 VertexOffset = 0;
		EBLASState State = EBLASState::None;
	};

	struct FRayTracingEntries
	{
		explicit FRayTracingEntries(uint32 NumPoseBytes)
			: Entries(NumPoseBytes)
		{
		}

		FSlotTable Entries;
		FRayTracingGeometryPool Geometries;
		TArray<FRayTracingSlotGeometry> Slots;
	};

	struct FRayTracingSlot
	{
		int8 AdmittedLOD = INDEX_NONE;
		int8 RayTracedLOD = INDEX_NONE;
	};
#endif

	struct FLODTable
	{
		explicit FLODTable(uint32 InNumPoseBytes)
			: RasterEntries(Layout::GetNumRasterEntryBytes(InNumPoseBytes))
			, NumPoseBytes(InNumPoseBytes)
		{
		}

		FSlotTable RasterEntries;
		int32 SourceHandle = INDEX_NONE;
		int32 Handle = INDEX_NONE;
		int32 PrimitiveHandle = INDEX_NONE;
		int32 LODIndex = INDEX_NONE;
		uint32 NumPoseBytes = 0;
		RecomputeTangents::EMode RecomputeMode = RecomputeTangents::EMode::Off;
		bool bHasDeformationInputs = false;
#if RHI_RAYTRACING
		TUniquePtr<FRayTracingEntries> RayTracing;
		FRayTracingGeometryInitializer RayTracingGeometryTemplate;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> RayTracingUniformBuffer;
		uint64 RayTracingBLASBytesPerSlot = 0;
		uint32 RayTracingTrianglesPerSlot = 0;
		bool bRayTracingPending = false;

		bool SupportsRayTracing() const
		{
			return RayTracingTrianglesPerSlot > 0;
		}

		const FSlotTable& GetRayTracedEntries(bool bSharesRasterEntries) const
		{
			return bSharesRasterEntries ? RasterEntries : RayTracing->Entries;
		}
#endif

		bool HasEntries() const
		{
			bool bHasRayTracingEntries = false;
#if RHI_RAYTRACING
			bHasRayTracingEntries = RayTracing && (RayTracing->Entries.GetNumActive() != 0);
#endif
			return (RasterEntries.GetNumActive() != 0) || bHasRayTracingEntries;
		}
	};

	/** A primitive's instances in FSkinningCacheInstances, and their LOD selection rules. */
	struct FInstanceRange
	{
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
		uint32 LayoutGeneration = 0;
		TArray<float, TInlineAllocator<8>> LODScreenSizes;
		TArray<float, TInlineAllocator<8>> LODHysteresis;
	};

	enum class EDrawMode : uint8
	{
		Inline,
		Cache,
	};

	struct FRasterState
	{
		bool IsCachedLOD(int32 LODIndex) const
		{
			return (LODMask & (1u << LODIndex)) != 0;
		}

		uint16 LODMask = MAX_uint16;
		EDrawMode DrawMode = EDrawMode::Inline;
		bool bDrawsReadEntries = false;
	};

#if RHI_RAYTRACING
	struct FRayTracingState
	{
		TArray<FRayTracingSlot> Slots;
		TBitArray<> ProviderActiveSlots;
		TArray<uint32> InstanceIndices;
		TArray<uint32> SlotOffsets;

		static uint32 GetInvalidSlotGroup(uint32 NumSlots)
		{
			return NumSlots;
		}

		static int32 GetNumSlotOffsets(uint32 NumSlots)
		{
			return int32(GetInvalidSlotGroup(NumSlots)) + 2;
		}

		bool HasSlotGroups(uint32 NumSlots) const
		{
			return SlotOffsets.Num() == GetNumSlotOffsets(NumSlots);
		}

		TConstArrayView<uint32> GetGroupInstances(uint32 Group) const
		{
			const uint32 FirstInstance = SlotOffsets[Group];
			return MakeArrayView(InstanceIndices).Slice(FirstInstance, SlotOffsets[Group + 1] - FirstInstance);
		}

		TArray<FSkinningRayTracingSlot> RayTracedSlots;
		TArray<uint32> StaticPoseInstanceIndices;
		uint32 NumPlansSinceRelevant = 0;
		bool bSharesRasterEntries = false;
		bool bHasBuiltSlots = false;
	};
#endif

	struct FPrimitive
	{
		bool UsesRaster() const
		{
			return EnumHasAnyFlags(Use, EUse::Raster);
		}

		bool UsesRayTracing() const
		{
			return EnumHasAnyFlags(Use, EUse::RayTracing);
		}

		FHandOffKey GetHandOffKey() const
		{
			return
			{
				   .MeshObject = MeshObject
				,  .RenderData = RenderData
				,  .NumSlots = NumSlots
				,  .Use = uint8(Use)
				,  .bRequired = bRequired
				,  .bReportsActiveSlots = bReportsActiveSlots
			};
		}

		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshRenderData* RenderData = nullptr;

		TArray<int32, TInlineAllocator<8>> LODTablesByLOD;
		FInstanceRange Instances;
#if RHI_RAYTRACING
		FRayTracingState RayTracing;
#endif

		int32 PrimitiveIndex = INDEX_NONE;
		int32 Handle = INDEX_NONE;
		uint32 NumSlots = 0;
		int32 MaxLOD = 0;
		FLODRange ResidentLODs;
		FLODRange SelectableLODs;
		TOptional<uint32> SelectedPoseRevision;

		FRasterState Raster;
		EUse Use = EUse::None;
		EMeshKind MeshKind = EMeshKind::Instanced;

		bool bRequired = false;
		bool bReportsActiveSlots = false;
		bool bAreInstancesDirty = true;
	};

	/** A primitive's existing LOD tables, most detailed first: for (FLODTable& LODTable : FLODTableRange(Primitive.LODTablesByLOD, LODTables)). */
	class FLODTableRange
	{
	public:
		class FIterator
		{
		public:
			FIterator(const FLODTableRange& InRange, int32 InLODIndex)
				: Range(InRange)
				, LODIndex(InLODIndex)
			{
				SkipMissing();
			}

			FLODTable& operator*() const
			{
				return *Range.LODTables[Range.LODTablesByLOD[LODIndex]];
			}

			FIterator& operator++()
			{
				++LODIndex;
				SkipMissing();
				return *this;
			}

			bool operator!=(const FIterator& Other) const
			{
				return LODIndex != Other.LODIndex;
			}

		private:
			void SkipMissing()
			{
				while (LODIndex < Range.LODTablesByLOD.Num() && Range.LODTablesByLOD[LODIndex] == INDEX_NONE)
				{
					++LODIndex;
				}
			}

			const FLODTableRange& Range;
			int32 LODIndex;
		};

		FLODTableRange(TConstArrayView<int32> InLODTablesByLOD, TSparseArray<TUniquePtr<FLODTable>>& InLODTables)
			: LODTablesByLOD(InLODTablesByLOD)
			, LODTables(InLODTables)
		{
		}

		FIterator begin() const
		{
			return FIterator(*this, 0);
		}

		FIterator end() const
		{
			return FIterator(*this, LODTablesByLOD.Num());
		}

	private:
		TConstArrayView<int32> LODTablesByLOD;
		TSparseArray<TUniquePtr<FLODTable>>& LODTables;
	};
}
