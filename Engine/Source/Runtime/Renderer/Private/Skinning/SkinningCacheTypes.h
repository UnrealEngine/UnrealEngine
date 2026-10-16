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

	struct FPrimitiveDesc
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshObject* PreviousMeshObject = nullptr;

		uint32 NumSlots = 0;
		EUse Use = EUse::None;
		EMeshKind MeshKind = EMeshKind::Instanced;

		bool bRequired = false;
		bool bUseRasterSkinningCache = false;
		bool bReportsActiveSlots = false;
	};

	enum class EPoseUpdate : uint8
	{
		None,
		Changed,
		ResetsHistory,
	};

	struct FMeshObjectUpdate
	{
		int32 PrimitiveIndex = INDEX_NONE;
		int32 LODIndex = 0;
		float ScreenRadiusSquared = 0.0f;
		EPoseUpdate PoseUpdate = EPoseUpdate::Changed;
	};

	struct FVisualizationDraw
	{
		const FSkeletalMeshLODRenderData* LODData = nullptr;
		int32 LODIndex = 0;
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
	};
}

/** The cache's registry records (persistent across frames). */
namespace UE::SkinningCache::Private
{
	void AddCacheOnScreenMessage();
	void RemoveCacheOnScreenMessage();

#if RHI_RAYTRACING
	/** The BLAS of one slot in one LOD table, over the slot's raster entry (no ray tracing LOD bias) or its own entry. */
	struct FRayTracingSlotGeometry
	{
		int32 Geometry = INDEX_NONE;
		uint32 VertexOffset = 0;
		EBLASState State = EBLASState::None;
	};

	struct FRayTracingEntries
	{
		explicit FRayTracingEntries(uint32 NumVertices)
			: Entries(Layout::GetNumPoseBytes(NumVertices))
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
		explicit FLODTable(uint32 InNumVertices)
			: RasterEntries(Layout::GetNumRasterEntryBytes(InNumVertices))
			, NumVertices(InNumVertices)
		{
		}

		FSlotTable RasterEntries;
		FLODSource Source;
		int32 Handle = INDEX_NONE;
		int32 PrimitiveHandle = INDEX_NONE;
		int32 LODIndex = INDEX_NONE;
		uint32 NumVertices = 0;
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
#endif
	};

	/** A primitive's instances in FSkinningCacheInstances, and their LOD selection rules. */
	struct FInstanceRange
	{
		uint32 FirstInstance = 0;
		uint32 NumInstances = 0;
		/** The instances' layout generation at the range's last change. */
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
		/** Decided by the previous plan. */
		EDrawMode DrawMode = EDrawMode::Inline;
		/** Its draws read entries this frame or the next. */
		bool bDrawsReadEntries = false;
	};

#if RHI_RAYTRACING
	struct FRayTracingState
	{
		TArray<FRayTracingSlot> Slots;
		TBitArray<> ProviderActiveSlots;

		/** Grouped by slot (SlotOffsets): one group per slot, then the invalid slot group for instances whose slot is out of range. */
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

		/** What GetRayTracingView returns. */
		TArray<FSkinningRayTracingSlot> RayTracedSlots;
		TArray<uint32> StaticPoseInstanceIndices;

		uint32 NumPlansSinceRelevant = 0;

		/** No ray tracing LOD bias: ray traced slots use the raster entries. */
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
		/** Last LOD with vertices. */
		int32 MaxLOD = 0;
		FLODRange ResidentLODs;
		FLODRange SelectableLODs;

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
