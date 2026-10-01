// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheUtils.h"

#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "SceneManagement.h"

#if RHI_RAYTRACING
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "InstanceDataSceneProxy.h"
#include "LocalVertexFactory.h"
#include "LogRenderer.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RayTracingGeometry.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "SceneUniformBuffer.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#endif

#if RHI_RAYTRACING

DECLARE_GPU_STAT(SkinningCache);

DECLARE_STATS_GROUP(TEXT("SkinningCache"), STATGROUP_SkinningCache, STATCAT_Advanced);
DECLARE_MEMORY_STAT(TEXT("Ray Tracing Page Memory"), STAT_SkinningCache_PageMemory, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("BLAS Memory"), STAT_SkinningCache_BLASMemory, STATGROUP_SkinningCache);
// Accumulators: each scene's cache reports its changes, so the stats total all scenes instead of the last scene updated.
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Active Slots"), STAT_SkinningCache_ActiveSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Built Slots"), STAT_SkinningCache_BuiltSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Initial Build Triangles"), STAT_SkinningCache_InitialBuildTriangles, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Refit Candidates"), STAT_SkinningCache_RefitCandidates, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Refits Granted"), STAT_SkinningCache_RefitsGranted, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Refits Skipped"), STAT_SkinningCache_RefitsSkipped, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Duplicate Updates Skipped"), STAT_SkinningCache_DuplicateUpdatesSkipped, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Ray Tracing Admitted Memory"), STAT_SkinningCache_AdmittedMemory, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots"), STAT_SkinningCache_AdmittedSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Over Budget Slots"), STAT_SkinningCache_OverBudgetSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Fallback Instances"), STAT_SkinningCache_FallbackInstances, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Priority Views"), STAT_SkinningCache_PriorityViews, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 0"), STAT_SkinningCache_AdmittedSlotsLOD0, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 1"), STAT_SkinningCache_AdmittedSlotsLOD1, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 2"), STAT_SkinningCache_AdmittedSlotsLOD2, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 3"), STAT_SkinningCache_AdmittedSlotsLOD3, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 4"), STAT_SkinningCache_AdmittedSlotsLOD4, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 5"), STAT_SkinningCache_AdmittedSlotsLOD5, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 6"), STAT_SkinningCache_AdmittedSlotsLOD6, STATGROUP_SkinningCache);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Ray Tracing Admitted Slots LOD 7"), STAT_SkinningCache_AdmittedSlotsLOD7, STATGROUP_SkinningCache);

CSV_DEFINE_CATEGORY(SkinningCache, true);

static int32 GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame = 250000;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame(
	TEXT("r.Skinning.Cache.RayTracing.MaxInitialBuildTrianglesPerFrame"),
	GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame,
	TEXT("Maximum number of triangles of newly active instanced skinned mesh ray tracing cache slots skinned and built per frame, so mass\n")
	TEXT("activations spread over frames (slots waiting for their first build use static ray tracing geometry). Highest ray tracing priority first;\n")
	TEXT("at least one slot is built per frame while any is waiting. Refits share the dynamic geometry budget instead. 0 = unlimited."),
	ECVF_RenderThreadSafe);

static float GSkinningCacheRayTracingResidentPriorityMargin = 0.0f;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingResidentPriorityMargin(
	TEXT("r.Skinning.Cache.RayTracing.ResidentPriorityMargin"),
	GSkinningCacheRayTracingResidentPriorityMargin,
	TEXT("Priority bonus of admitted slots against newcomers; priority is screen size squared, so 0.25 keeps a slot up to ~12% farther away than a newcomer.\n")
	TEXT("Trades closest-first admission for fewer BLAS builds while the camera moves. 0 = strictly closest first."),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheRayTracingBudgetMB = 256;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingBudgetMB(
	TEXT("r.Skinning.Cache.RayTracing.BudgetMB"),
	GSkinningCacheRayTracingBudgetMB,
	TEXT("Scene-wide memory budget of the instanced skinned mesh ray tracing cache: vertex blocks and BLASes of admitted slots. Slots compete by\n")
	TEXT("screen size in ray traced views, coarsest LOD first, then finer LODs with the remaining budget; the rest trace static geometry. 0 = unlimited."),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheRayTracingPageSizeMB = 16;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingPageSizeMB(
	TEXT("r.Skinning.Cache.RayTracing.PageSizeMB"),
	GSkinningCacheRayTracingPageSizeMB,
	TEXT("Size of the vertex buffer pages the ray tracing cache sub-allocates slot vertices from (1-512; typed views limit larger buffers).\n")
	TEXT("Slots larger than a page get their own page. Applied when the cache is created."),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheRayTracingPageIdleFrames = 60;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingPageIdleFrames(
	TEXT("r.Skinning.Cache.RayTracing.PageIdleFrames"),
	GSkinningCacheRayTracingPageIdleFrames,
	TEXT("Frames a deactivated slot's vertex block and BLAS are kept for reuse, and an empty page is kept, before they are released.\n")
	TEXT("Pages: applied when the cache is created."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheAudit = 0;
static FAutoConsoleVariableRef CVarSkinningCacheAudit(
	TEXT("r.Skinning.Cache.Audit"),
	GSkinningCacheAudit,
	TEXT("Validates the ray tracing cache's slot, block, BLAS and view bookkeeping after every scene update and logs inconsistencies as errors."),
	ECVF_RenderThreadSafe);
#endif

namespace UE::SkinningCache::Private
{
	constexpr uint32 RelevanceFrames = 60;

	static uint64 GetRayTracingBudgetBytes()
	{
		return uint64(FMath::Max(GSkinningCacheRayTracingBudgetMB, 0)) * 1024u * 1024u;
	}

	static float GetResidentPriorityMargin()
	{
		return FMath::Max(GSkinningCacheRayTracingResidentPriorityMargin, 0.0f);
	}

	static float GetSkeletalMeshLODRadiusScale()
	{
		static const TConsoleVariableData<float>* CVar = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.SkeletalMeshLODRadiusScale"));
		return CVar ? CVar->GetValueOnRenderThread() : 1.0f;
	}

	// A variable reference, so it has no render thread copy.
	static int32 GetSkeletalMeshLODBias()
	{
		static IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMeshLODBias"));
		return CVar ? CVar->GetInt() : 0;
	}

	static int32 GetRayTracingSkeletalMeshLODBias()
	{
		static const TConsoleVariableData<int32>* CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.RayTracing.Geometry.SkeletalMeshes.LODBias"));
		return CVar ? CVar->GetValueOnRenderThread() : 0;
	}

	/** Built by the dynamic geometry manager; bypasses its build requests and residency eviction. */
	class FSkinnedRayTracingGeometry final : public FRayTracingGeometry
	{
	public:
		virtual void InitResource(FRHICommandListBase& RHICmdList) override
		{
			FRenderResource::InitResource(RHICmdList);
		}

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
			CreateRayTracingGeometry(RHICmdList, ERTAccelerationStructureBuildPriority::Skip);
		}
	};

	static int32 GetCoarsestLOD(const FSkeletalMeshRenderData& RenderData)
	{
		for (int32 LODIndex = RenderData.LODRenderData.Num() - 1; LODIndex >= 0; --LODIndex)
		{
			if (RenderData.LODRenderData[LODIndex].GetNumVertices() > 0)
			{
				return LODIndex;
			}
		}

		return INDEX_NONE;
	}

	/** A BLAS is created over one block and never rebound. */
	class FRayTracingGeometryPool
	{
	public:
		~FRayTracingGeometryPool()
		{
			for (TUniquePtr<FSkinnedRayTracingGeometry>& Geometry : Geometries)
			{
				Geometry->ReleaseResource();
			}
		}

		int32 Create(FRHICommandListBase& RHICmdList, const FRayTracingGeometryInitializer& Template, FRHIBuffer* VertexBuffer, uint32 VertexBufferOffset, int32 LODIndex, uint32 Slot)
		{
			FRayTracingGeometryInitializer Initializer = Template;

			for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
			{
				Segment.VertexBuffer = VertexBuffer;
				Segment.VertexBufferOffset = VertexBufferOffset;
			}

			static const FName DebugName(TEXT("SkinningCache"));
			Initializer.DebugName = FDebugName(DebugName, int32(Slot));

			TUniquePtr<FSkinnedRayTracingGeometry> Geometry = MakeUnique<FSkinnedRayTracingGeometry>();
			Geometry->LODIndex = int8(LODIndex);
			Geometry->SetInitializer(MoveTemp(Initializer));
			Geometry->InitResource(RHICmdList);

			if (!Geometry->GetRHI())
			{
				Geometry->ReleaseResource();
				return INDEX_NONE;
			}

			Bytes += Geometry->GetSizeInfo().ResultSize;
			return Geometries.Add(MoveTemp(Geometry));
		}

		uint64 Release(int32 Index)
		{
			const uint64 ResultSize = Geometries[Index]->GetSizeInfo().ResultSize;
			Bytes -= ResultSize;
			Geometries[Index]->ReleaseResource();
			Geometries.RemoveAt(Index);
			return ResultSize;
		}

		FSkinnedRayTracingGeometry& Get(int32 Index) const
		{
			return *Geometries[Index];
		}

		bool IsValidIndex(int32 Index) const
		{
			return Geometries.IsValidIndex(Index);
		}

		int32 Num() const
		{
			return Geometries.Num();
		}

		uint64 GetBytes() const
		{
			return Bytes;
		}

	private:
		TSparseArray<TUniquePtr<FSkinnedRayTracingGeometry>> Geometries;
		uint64 Bytes = 0;
	};

	struct FRayTracingLODTable
	{
		explicit FRayTracingLODTable(uint32 BlockSize)
			: SlotTable(BlockSize)
		{
		}

		// Segments without vertex buffers; each BLAS points them at its block once, at creation.
		FRayTracingGeometryInitializer GeometryTemplate;

		// Block payloads index Geometries.
		FSkinningCacheSlotTable SlotTable;
		UE::SkinningCache::Private::FRayTracingGeometryPool Geometries;

		// Traced = built or pending.
		TBitArray<> BuiltBits;
		TArray<FSkinningRayTracingSlot> SlotGeometry;
		TArray<FRDGPooledBuffer*> PageBuffers;

		FShaderResourceViewRHIRef SourcePositions;
		FShaderResourceViewRHIRef SourceTangents;
		FShaderResourceViewRHIRef WeightLookup;
		FShaderResourceViewRHIRef Weights;
		TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> UniformBuffer;

		uint64 BytesPerSlot = 0;

		int32 SlotSetIndex = INDEX_NONE;
		int32 LODIndex = INDEX_NONE;
		uint32 NumVertices = 0;
		uint32 NumTrianglesPerSlot = 0;
		uint32 WeightStride = 0;
		uint32 MaxInfluences = 0;
		uint32 WeightIndexSize = 0;
		uint32 WeightSize = 0;
		bool bVariableInfluences = false;
	};

	struct FSlotLODState
	{
		float ScreenRadiusSquared = 0.0f;

		// The slot's LOD before the ray tracing rule (after bias and clamps). It is the hysteresis reference, as skeletal meshes use their
		// rendered LOD: with a bias or clamp the band shifts the same way it does for skeletal meshes.
		int8 RasterLOD = INDEX_NONE;

		// INDEX_NONE = static fallback.
		int8 AdmittedLOD = INDEX_NONE;
		int8 TracedLOD = INDEX_NONE;
	};

	struct FSlotSet
	{
		// Never empty; the first primitive provides the skinning header and the mesh object.
		TArray<int32, TInlineAllocator<1>> Primitives;
		TOptional<FSkinningAssetBatchKey> BatchKey;
		const FSkeletalMeshObject* MeshObject = nullptr;

		// Per LOD; INDEX_NONE and 0 when the LOD has no table.
		TArray<int32, TInlineAllocator<8>> LODTableByLOD;
		TArray<uint64, TInlineAllocator<8>> CostByLOD;
		TArray<float, TInlineAllocator<8>> ScreenSizes;
		TArray<float, TInlineAllocator<8>> Hysteresis;

		// Per slot. Priorities is separate because initial build selection reads it contiguously.
		TBitArray<> ProviderActiveSlots;
		TArray<float> Priorities;
		TArray<FSlotLODState> SlotLODs;
		TArray<FSkinningRayTracingSlot> TracedSlots;

		TArray<FRDGPooledBuffer*> PageBuffers;

		uint32 NumSlots = 0;

		// Its table exists for the slot set's lifetime.
		int32 CoarsestLOD = INDEX_NONE;
		int32 LODTablesFirstResidentLOD = INDEX_NONE;
		int32 TracedMinLOD = INDEX_NONE;

		// Finest raster LOD among the primitives; slots never trace finer.
		int32 RasterLODFloor = 0;

		bool bReportsActiveSlots = false;
		bool bRecentlyGathered = false;
		bool bRetryEntries = false;

		// Highest MeshObject->GetMinLOD() among the primitives, refreshed every scene update.
		int32 PrimitivesMinLOD = 0;

		// At least every primitive's component minimum (PrimitivesMinLOD: the slots are shared) and the first resident LOD, and never a LOD
		// that is about to stream out (PendingFirstLODIdx above CurrentFirstLODIdx).
		int32 GetMinLOD() const
		{
			const int32 PendingFirstLOD = MeshObject->GetSkeletalMeshRenderData().PendingFirstLODIdx;
			return FMath::Clamp(FMath::Max3(PrimitivesMinLOD, GetFirstResidentLOD(), PendingFirstLOD), 0, CoarsestLOD);
		}

		int32 GetFirstResidentLOD() const
		{
			return FMath::Clamp(int32(MeshObject->GetSkeletalMeshRenderData().CurrentFirstLODIdx), 0, CoarsestLOD);
		}

		void SetNumSlots(uint32 InNumSlots)
		{
			NumSlots = InNumSlots;
			ProviderActiveSlots.SetNum(int32(InNumSlots), !bReportsActiveSlots);
			Priorities.SetNumZeroed(int32(InNumSlots));
			SlotLODs.SetNum(int32(InNumSlots));
			TracedSlots.SetNum(int32(InNumSlots));
		}
	};
}

#endif // RHI_RAYTRACING

#if RHI_RAYTRACING

class FSkinningCacheSkinCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheSkinCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheSkinCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_SRV(Buffer<uint>, SlotList)
		SHADER_PARAMETER_SRV(Buffer<float>, SourcePositions)
		SHADER_PARAMETER_SRV(Buffer<float4>, SourceTangents)
		SHADER_PARAMETER_SRV(Buffer<uint>, Weights)
		SHADER_PARAMETER_SRV(Buffer<uint>, WeightLookup)
		SHADER_PARAMETER_UAV(RWBuffer<uint>, OutVertices)
		SHADER_PARAMETER(uint32, PrimitiveIndex)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, SlotListOffset)
		SHADER_PARAMETER(uint32, WeightStride)
		SHADER_PARAMETER(uint32, MaxInfluences)
		SHADER_PARAMETER(uint32, WeightIndexSize)
		SHADER_PARAMETER(uint32, WeightSize)
		SHADER_PARAMETER(uint32, bVariableInfluences)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsRayTracingEnabledForProject(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};
IMPLEMENT_GLOBAL_SHADER(FSkinningCacheSkinCS, "/Engine/Private/Skinning/SkinningCache.usf", "SkinningCacheSkinCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningCacheSkinPassParameters, )
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SlotList)
	RDG_BUFFER_ACCESS_ARRAY(Outputs)
END_SHADER_PARAMETER_STRUCT()

FSkinningCache::FSkinningCache()
	: VertexPages(
		TEXT("SkinningCache.RayTracingPage"),
		uint32(FMath::Clamp(GSkinningCacheRayTracingPageSizeMB, 1, 512)) * 1024u * 1024u,
		uint32(FMath::Max(GSkinningCacheRayTracingPageIdleFrames, 0)))
	, InitialBuilds(MakeUnique<FRayTracingInitialBuilds>())
{
}

FSkinningCache::~FSkinningCache()
{
	ReportStats(FReportedStats());
}

#define SKINNING_CACHE_REPORT_DWORD(Stat, Field) \
	if (Stats.Field > ReportedStats.Field) \
	{ \
		INC_DWORD_STAT_BY(Stat, uint32(Stats.Field - ReportedStats.Field)); \
	} \
	else if (Stats.Field < ReportedStats.Field) \
	{ \
		DEC_DWORD_STAT_BY(Stat, uint32(ReportedStats.Field - Stats.Field)); \
	}

#define SKINNING_CACHE_REPORT_MEMORY(Stat, Field) \
	if (Stats.Field > ReportedStats.Field) \
	{ \
		INC_MEMORY_STAT_BY(Stat, Stats.Field - ReportedStats.Field); \
	} \
	else if (Stats.Field < ReportedStats.Field) \
	{ \
		DEC_MEMORY_STAT_BY(Stat, ReportedStats.Field - Stats.Field); \
	}

void FSkinningCache::ReportStats(const FReportedStats& Stats)
{
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_PageMemory, PageBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_BLASMemory, BLASBytes);
	SKINNING_CACHE_REPORT_MEMORY(STAT_SkinningCache_AdmittedMemory, AdmittedBytes);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_ActiveSlots, ActiveSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_BuiltSlots, BuiltSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlots, AdmittedSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_OverBudgetSlots, OverBudgetSlots);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_FallbackInstances, FallbackInstances);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_PriorityViews, PriorityViews);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD0, AdmittedSlotsByLOD[0]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD1, AdmittedSlotsByLOD[1]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD2, AdmittedSlotsByLOD[2]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD3, AdmittedSlotsByLOD[3]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD4, AdmittedSlotsByLOD[4]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD5, AdmittedSlotsByLOD[5]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD6, AdmittedSlotsByLOD[6]);
	SKINNING_CACHE_REPORT_DWORD(STAT_SkinningCache_AdmittedSlotsLOD7, AdmittedSlotsByLOD[7]);
	ReportedStats = Stats;
}

#undef SKINNING_CACHE_REPORT_DWORD
#undef SKINNING_CACHE_REPORT_MEMORY

void FSkinningCache::UpdatePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots)
{
	if (const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex))
	{
		const FSlotSet& SlotSet = *SlotSets[Primitive->SlotSetIndex];
		const bool bSameBatch = BatchKey ? (SlotSet.BatchKey.IsSet() && SlotSet.BatchKey.GetValue() == *BatchKey) : !SlotSet.BatchKey.IsSet();

		if (NumSlots > 0 && Primitive->MeshObject == MeshObject && bSameBatch && SlotSet.bReportsActiveSlots == bReportsActiveSlots)
		{
			// Capacity only: existing slots keep their blocks, BLASes and built state.
			if (SlotSet.NumSlots != NumSlots)
			{
				ResizeSlotSet(Primitive->SlotSetIndex, NumSlots);
			}
			return;
		}
	}

	RemovePrimitive(GraphBuilder, PrimitiveIndex);

	if (NumSlots == 0 || MeshObject == nullptr || !IsRayTracingEnabled())
	{
		return;
	}

	if (AddPrimitive(GraphBuilder.RHICmdList, PrimitiveIndex, *MeshObject, NumSlots, BatchKey, bReportsActiveSlots) == ECreateResult::NotReady)
	{
		FPendingPrimitive& Pending = PendingPrimitives.Add(PrimitiveIndex);
		Pending.MeshObject = MeshObject;
		Pending.NumSlots = NumSlots;
		Pending.bReportsActiveSlots = bReportsActiveSlots;

		if (BatchKey)
		{
			Pending.BatchKey = *BatchKey;
		}
	}
}

void FSkinningCache::RemovePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex)
{
	PendingPrimitives.Remove(PrimitiveIndex);
	DirtyInstancePrimitives.Remove(PrimitiveIndex);
	DirtyFallbackPrimitives.Remove(PrimitiveIndex);

	if (const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex))
	{
		const int32 SlotSetIndex = Primitive->SlotSetIndex;
		Primitives.RemoveAt(PrimitiveHandles[PrimitiveIndex]);
		PrimitiveHandles[PrimitiveIndex] = INDEX_NONE;

		FSlotSet& SlotSet = *SlotSets[SlotSetIndex];
		SlotSet.Primitives.RemoveSingleSwap(PrimitiveIndex);

		if (SlotSet.Primitives.IsEmpty())
		{
			RemoveSlotSet(SlotSetIndex);
		}
		else
		{
			// Every primitive of a batch key renders the same asset; the removed one's mesh object goes away with it.
			SlotSet.MeshObject = GetPrimitive(SlotSet.Primitives[0]).MeshObject;
		}
	}
}

FSkinningCache::FPrimitive* FSkinningCache::FindPrimitive(int32 PrimitiveIndex)
{
	const int32 Handle = PrimitiveHandles.IsValidIndex(PrimitiveIndex) ? PrimitiveHandles[PrimitiveIndex] : INDEX_NONE;
	return Handle != INDEX_NONE ? &Primitives[Handle] : nullptr;
}

const FSkinningCache::FPrimitive* FSkinningCache::FindPrimitive(int32 PrimitiveIndex) const
{
	return const_cast<FSkinningCache*>(this)->FindPrimitive(PrimitiveIndex);
}

FSkinningCache::FPrimitive& FSkinningCache::GetPrimitive(int32 PrimitiveIndex)
{
	FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);
	check(Primitive);
	return *Primitive;
}

const FSkinningCache::FPrimitive& FSkinningCache::GetPrimitive(int32 PrimitiveIndex) const
{
	return const_cast<FSkinningCache*>(this)->GetPrimitive(PrimitiveIndex);
}

void FSkinningCache::AddPrimitiveRecord(int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, int32 SlotSetIndex)
{
	if (const int32 OldNum = PrimitiveHandles.Num(); PrimitiveIndex >= OldNum)
	{
		// One growth (with TArray's slack) for all missing indices.
		PrimitiveHandles.AddUninitialized(PrimitiveIndex + 1 - OldNum);

		for (int32 Index = OldNum; Index <= PrimitiveIndex; ++Index)
		{
			PrimitiveHandles[Index] = INDEX_NONE;
		}
	}

	check(PrimitiveHandles[PrimitiveIndex] == INDEX_NONE);
	PrimitiveHandles[PrimitiveIndex] = Primitives.Emplace();
	FPrimitive& Primitive = Primitives[PrimitiveHandles[PrimitiveIndex]];
	Primitive.MeshObject = &MeshObject;
	Primitive.SlotSetIndex = SlotSetIndex;
	Primitive.RegisteredFrame = uint32(GFrameCounterRenderThread);
	DirtyInstancePrimitives.Add(PrimitiveIndex);

	if (PrimitiveIndex >= LastGatheredFrames.Num())
	{
		LastGatheredFrames.SetNumZeroed(PrimitiveIndex + 1);
	}

	// The index may have belonged to an earlier primitive.
	LastGatheredFrames[PrimitiveIndex] = 0;
}

void FSkinningCache::UpdatePendingPrimitives(FRHICommandListBase& RHICmdList)
{
	for (auto It = PendingPrimitives.CreateIterator(); It; ++It)
	{
		const FPendingPrimitive& Pending = It.Value();

		if (AddPrimitive(RHICmdList, It.Key(), *Pending.MeshObject, Pending.NumSlots, Pending.BatchKey.GetPtrOrNull(), Pending.bReportsActiveSlots) != ECreateResult::NotReady)
		{
			It.RemoveCurrent();
		}
	}
}

FSkinningCache::ECreateResult FSkinningCache::AddPrimitive(FRHICommandListBase& RHICmdList, int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots)
{
	using namespace UE::SkinningCache::Private;

	if (const int32* ExistingSlotSetIndex = BatchKey ? SlotSetIndices.Find(*BatchKey) : nullptr)
	{
		FSlotSet& SlotSet = *SlotSets[*ExistingSlotSetIndex];

		if (SlotSet.bReportsActiveSlots == bReportsActiveSlots)
		{
			SlotSet.Primitives.Add(PrimitiveIndex);
			AddPrimitiveRecord(PrimitiveIndex, MeshObject, *ExistingSlotSetIndex);

			if (SlotSet.NumSlots != NumSlots)
			{
				ResizeSlotSet(*ExistingSlotSetIndex, NumSlots);
			}
			return ECreateResult::Created;
		}
	}

	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const int32 CoarsestLOD = GetCoarsestLOD(RenderData);
	ECreateResult Result = ECreateResult::Unsupported;
	TUniquePtr<FRayTracingLODTable> CoarsestLODTable = CreateLODTable(RHICmdList, MeshObject, CoarsestLOD, Result);

	if (!CoarsestLODTable)
	{
		return Result;
	}

	TUniquePtr<FSlotSet> NewSlotSet = MakeUnique<FSlotSet>();
	FSlotSet& SlotSet = *NewSlotSet;
	SlotSet.Primitives.Add(PrimitiveIndex);
	SlotSet.MeshObject = &MeshObject;
	SlotSet.bReportsActiveSlots = bReportsActiveSlots;
	SlotSet.CoarsestLOD = CoarsestLOD;
	SlotSet.PrimitivesMinLOD = MeshObject.GetMinLOD();

	if (BatchKey)
	{
		SlotSet.BatchKey = *BatchKey;
	}

	for (int32 LODIndex = 0; LODIndex <= CoarsestLOD; ++LODIndex)
	{
		SlotSet.LODTableByLOD.Add(INDEX_NONE);
		SlotSet.CostByLOD.Add(0);
		SlotSet.ScreenSizes.Add(MeshObject.LODInfo.IsValidIndex(LODIndex) ? MeshObject.LODInfo[LODIndex].ScreenSize.GetValue() : 0.0f);
		SlotSet.Hysteresis.Add(MeshObject.LODInfo.IsValidIndex(LODIndex) ? MeshObject.LODInfo[LODIndex].LODHysteresis : 0.0f);
	}

	SlotSet.CostByLOD[CoarsestLOD] = CoarsestLODTable->BytesPerSlot;

	const int32 SlotSetIndex = SlotSets.Add(MoveTemp(NewSlotSet));
	SlotSet.LODTableByLOD[CoarsestLOD] = AddLODTable(MoveTemp(CoarsestLODTable), SlotSetIndex, 0);
	AddPrimitiveRecord(PrimitiveIndex, MeshObject, SlotSetIndex);

	if (BatchKey)
	{
		SlotSetIndices.Add(*BatchKey, SlotSetIndex);
	}

	ResizeSlotSet(SlotSetIndex, NumSlots);
	EnsureLODTables(RHICmdList, SlotSetIndex);

	return ECreateResult::Created;
}

int32 FSkinningCache::AddLODTable(TUniquePtr<FRayTracingLODTable> LODTable, int32 SlotSetIndex, uint32 NumSlots)
{
	LODTable->SlotSetIndex = SlotSetIndex;
	const int32 LODTableIndex = LODTables.Add(MoveTemp(LODTable));

	ResizeLODTable(LODTableIndex, NumSlots);
	return LODTableIndex;
}

void FSkinningCache::RemoveSlotSet(int32 SlotSetIndex)
{
	FSlotSet& SlotSet = *SlotSets[SlotSetIndex];

	for (int32 LODTableIndex : SlotSet.LODTableByLOD)
	{
		if (LODTableIndex != INDEX_NONE)
		{
			RemoveLODTable(LODTableIndex);
		}
	}

	if (SlotSet.BatchKey.IsSet())
	{
		const int32* KeySlotSetIndex = SlotSetIndices.Find(SlotSet.BatchKey.GetValue());

		if (KeySlotSetIndex && *KeySlotSetIndex == SlotSetIndex)
		{
			SlotSetIndices.Remove(SlotSet.BatchKey.GetValue());
		}
	}

	DirtyRequestSlotSets.Remove(SlotSetIndex);
	DirtyTracedSlotSets.Remove(SlotSetIndex);
	SlotSets.RemoveAt(SlotSetIndex);
}

void FSkinningCache::RemoveLODTable(int32 LODTableIndex)
{
	FRayTracingLODTable& LODTable = *LODTables[LODTableIndex];
	const uint32 FrameNumber = GFrameNumberRenderThread;

	// The slot set has no primitives left, so nothing is regrouped.
	LODTable.SlotTable.SetNumSlots(0, FrameNumber, [this, &LODTable](uint32 Slot)
	{
		TotalBuiltSlots -= LODTable.BuiltBits[Slot] ? 1 : 0;
	});

	TotalSlots -= LODTable.SlotGeometry.Num();
	PendingSlotChangeLODTables.Remove(LODTableIndex);
	InitialBuilds->RemoveSlots(LODTableIndex, 0);

	// Keep the BLASes and blocks until the frame advances; views or passes added this frame may reference them.
	RemovedLODTables.Add({ MoveTemp(LODTables[LODTableIndex]), FrameNumber });
	LODTables.RemoveAt(LODTableIndex);
}

void FSkinningCache::ResizeSlotSet(int32 SlotSetIndex, uint32 NumSlots)
{
	FSlotSet& SlotSet = *SlotSets[SlotSetIndex];
	SlotSet.SetNumSlots(NumSlots);

	for (int32 LODTableIndex : SlotSet.LODTableByLOD)
	{
		if (LODTableIndex != INDEX_NONE)
		{
			ResizeLODTable(LODTableIndex, NumSlots);
		}
	}

	// Regrouping also refreshes the fallback instances.
	for (int32 PrimitiveIndex : SlotSet.Primitives)
	{
		DirtyInstancePrimitives.Add(PrimitiveIndex);
	}

	DirtyRequestSlotSets.Add(SlotSetIndex);
	DirtyTracedSlotSets.Add(SlotSetIndex);
}

void FSkinningCache::ResizeLODTable(int32 LODTableIndex, uint32 NumSlots)
{
	FRayTracingLODTable& LODTable = *LODTables[LODTableIndex];
	const uint32 OldNumSlots = LODTable.SlotTable.GetNumSlots();
	bool bBuiltSlotsChanged = false;

	LODTable.SlotTable.SetNumSlots(NumSlots, GFrameNumberRenderThread, [this, &LODTable, &bBuiltSlotsChanged](uint32 Slot)
	{
		bBuiltSlotsChanged |= LODTable.SlotGeometry[Slot].Geometry != nullptr;
		ResetSlot(LODTable, Slot);
	});

	LODTable.BuiltBits.SetNum(int32(NumSlots), false);
	LODTable.SlotGeometry.SetNum(NumSlots);
	InitialBuilds->RemoveSlots(LODTableIndex, NumSlots);
	TotalSlots = TotalSlots - OldNumSlots + NumSlots;

	LODTable.PageBuffers.Reset();
	for (const FSkinningCacheSlotTable::FPageUse& PageUse : LODTable.SlotTable.GetPageUses())
	{
		LODTable.PageBuffers.Add(VertexPages.GetPooledBuffer(PageUse.PageIndex));
	}

	if (LODTable.SlotTable.HasPendingSlotChanges())
	{
		PendingSlotChangeLODTables.Add(LODTableIndex);
	}

	if (bBuiltSlotsChanged)
	{
		DirtyTracedSlotSets.Add(LODTable.SlotSetIndex);
	}
}

void FSkinningCache::SetRequestedActiveSlots(int32 PrimitiveIndex, const FSkinningActiveSlotBits& Requested)
{
	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);

	if (!Primitive)
	{
		return;
	}

	FSlotSet& SlotSet = *SlotSets[Primitive->SlotSetIndex];

	if (SlotSet.bReportsActiveSlots)
	{
		SlotSet.ProviderActiveSlots.SetRange(0, SlotSet.ProviderActiveSlots.Num(), false);
		SlotSet.ProviderActiveSlots.SetRangeFromRange(0, FMath::Min(Requested.Num(), SlotSet.ProviderActiveSlots.Num()), Requested.GetData());
	}
}

void FSkinningCache::AddViewSnapshots(TConstArrayView<FViewSnapshot> Views)
{
	// Only the latest frame's renders are kept, so frames without a scene update don't accumulate views.
	const uint64 FrameCounter = GFrameCounterRenderThread;
	if (PendingViewSnapshotsFrame != FrameCounter)
	{
		PendingViewSnapshots.Reset();
		PendingViewSnapshotsFrame = FrameCounter;
	}

	PendingViewSnapshots.Append(Views);
}

int32 FSkinningCache::BeginSceneUpdate(FRHICommandListBase& RHICmdList, TFunctionRef<int32(int32 PrimitiveIndex)> GetRasterLOD)
{
	using namespace UE::SkinningCache::Private;

	// Once per frame, so every scene update of a frame uses the views of all of the previous frame's renders. Frames without a render
	// keep the last views.
	const uint64 FrameCounter = GFrameCounterRenderThread;
	if (!PendingViewSnapshots.IsEmpty() && ViewSnapshotsFrame != FrameCounter)
	{
		ViewSnapshots = MoveTemp(PendingViewSnapshots);
		PendingViewSnapshots.Reset();
		ViewSnapshotsFrame = FrameCounter;
	}

	LODRadiusScale = GetSkeletalMeshLODRadiusScale();
	LODSelectionRanges.Reset();
	const uint32 FrameNumber = uint32(GFrameCounterRenderThread);

	for (TSparseArray<TUniquePtr<FSlotSet>>::TIterator It(SlotSets); It; ++It)
	{
		FSlotSet& SlotSet = **It;

		FMemory::Memzero(SlotSet.Priorities.GetData(), SlotSet.Priorities.Num() * sizeof(float));
		for (FSlotLODState& SlotLOD : SlotSet.SlotLODs)
		{
			SlotLOD.ScreenRadiusSquared = 0.0f;
		}

		// Registration counts as a gather; otherwise new primitives trace the static pose until their first gather.
		SlotSet.bRecentlyGathered = false;
		SlotSet.RasterLODFloor = SlotSet.CoarsestLOD;
		SlotSet.PrimitivesMinLOD = 0;
		uint32 NumInstances = 0;

		for (int32 PrimitiveIndex : SlotSet.Primitives)
		{
			const FPrimitive& Primitive = GetPrimitive(PrimitiveIndex);
			const uint32 LastGathered = FMath::Max(LastGatheredFrames[PrimitiveIndex], Primitive.RegisteredFrame);
			SlotSet.bRecentlyGathered |= LastGathered != 0 && FrameNumber - LastGathered <= RelevanceFrames;
			SlotSet.RasterLODFloor = FMath::Min(SlotSet.RasterLODFloor, FMath::Max(GetRasterLOD(PrimitiveIndex), 0));
			SlotSet.PrimitivesMinLOD = FMath::Max(SlotSet.PrimitivesMinLOD, Primitive.MeshObject->GetMinLOD());
			NumInstances += Primitive.SlotOffsets.Num() == int32(SlotSet.NumSlots) + 2 ? Primitive.SlotOffsets[SlotSet.NumSlots] : 0u;
		}

		// After PrimitivesMinLOD, which the tables and the traced LOD floor depend on.
		EnsureLODTables(RHICmdList, It.GetIndex());

		if (ViewSnapshots.IsEmpty() || !SlotSet.bRecentlyGathered || SlotSet.NumSlots == 0)
		{
			continue;
		}

		// Ranges split a slot set's slots, not its primitives, so ranges of primitives sharing slots never write the same slot.
		constexpr uint32 InstancesPerRange = 512;
		const uint32 NumRanges = FMath::Clamp(FMath::DivideAndRoundUp(NumInstances, InstancesPerRange), 1u, SlotSet.NumSlots);
		const uint32 SlotsPerRange = FMath::DivideAndRoundUp(SlotSet.NumSlots, NumRanges);

		for (uint32 FirstSlot = 0; FirstSlot < SlotSet.NumSlots; FirstSlot += SlotsPerRange)
		{
			LODSelectionRanges.Add({ It.GetIndex(), FirstSlot, FMath::Min(FirstSlot + SlotsPerRange, SlotSet.NumSlots) });
		}
	}

	return LODSelectionRanges.Num();
}

void FSkinningCache::SelectRayTracingLODs(int32 RangeIndex, TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData)
{
	using namespace UE::SkinningCache;

	const FRayTracingLODSelectionRange& Range = LODSelectionRanges[RangeIndex];
	FSlotSet& SlotSet = *SlotSets[Range.SlotSetIndex];

	for (int32 PrimitiveIndex : SlotSet.Primitives)
	{
		const FPrimitive& Primitive = GetPrimitive(PrimitiveIndex);
		const FInstanceSceneDataBuffers* InstanceData = GetInstanceData(PrimitiveIndex);

		if (!InstanceData || Primitive.SlotOffsets.Num() != int32(SlotSet.NumSlots) + 2)
		{
			continue;
		}

		for (uint32 Slot = Range.FirstSlot; Slot < Range.EndSlot; ++Slot)
		{
			float& Priority = SlotSet.Priorities[Slot];
			float& ScreenRadiusSquared = SlotSet.SlotLODs[Slot].ScreenRadiusSquared;

			for (uint32 Offset = Primitive.SlotOffsets[Slot]; Offset < Primitive.SlotOffsets[Slot + 1]; ++Offset)
			{
				const FBoxSphereBounds Bounds = InstanceData->GetInstanceWorldBounds(int32(Primitive.InstanceIndices[Offset]));
				const FScreenRadii Radii = ComputeScreenRadii(Bounds.Origin, float(Bounds.SphereRadius), ViewSnapshots, LODRadiusScale);
				ScreenRadiusSquared = FMath::Max(ScreenRadiusSquared, Radii.LOD);
				Priority = FMath::Max(Priority, Radii.RayTracing);
			}
		}
	}
}

void FSkinningCache::EnsureLODTables(FRHICommandListBase& RHICmdList, int32 SlotSetIndex)
{
	using namespace UE::SkinningCache::Private;

	FSlotSet& SlotSet = *SlotSets[SlotSetIndex];
	const int32 FirstResidentLOD = SlotSet.GetFirstResidentLOD();

	// A moved admission floor (a LOD about to stream out) drops traced LODs below it.
	if (const int32 MinLOD = SlotSet.GetMinLOD(); MinLOD != SlotSet.TracedMinLOD)
	{
		SlotSet.TracedMinLOD = MinLOD;
		DirtyTracedSlotSets.Add(SlotSetIndex);
	}

	if (FirstResidentLOD == SlotSet.LODTablesFirstResidentLOD && !SlotSet.bRetryEntries)
	{
		return;
	}

	SlotSet.LODTablesFirstResidentLOD = FirstResidentLOD;
	SlotSet.bRetryEntries = false;
	DirtyTracedSlotSets.Add(SlotSetIndex);

	// Tables stay once created: LOD selection clamps to the first resident LOD, so streamed out LODs lose their slots, and
	// the tables keep the source buffers they were created with.
	for (int32 LODIndex = FirstResidentLOD; LODIndex < SlotSet.CoarsestLOD; ++LODIndex)
	{
		if (SlotSet.LODTableByLOD[LODIndex] != INDEX_NONE)
		{
			continue;
		}

		ECreateResult Result = ECreateResult::Unsupported;
		TUniquePtr<FRayTracingLODTable> LODTable = CreateLODTable(RHICmdList, *SlotSet.MeshObject, LODIndex, Result);

		if (LODTable)
		{
			SlotSet.CostByLOD[LODIndex] = LODTable->BytesPerSlot;
			SlotSet.LODTableByLOD[LODIndex] = AddLODTable(MoveTemp(LODTable), SlotSetIndex, SlotSet.NumSlots);
		}
		else
		{
			SlotSet.bRetryEntries |= Result == ECreateResult::NotReady;
		}
	}
}

void FSkinningCache::ResetSlot(FRayTracingLODTable& LODTable, uint32 Slot)
{
	// Pending slots are exposed before they are built.
	LODTable.SlotGeometry[Slot].Geometry = nullptr;

	if (LODTable.BuiltBits[Slot])
	{
		LODTable.BuiltBits[Slot] = false;
		--TotalBuiltSlots;
	}
}

void FSkinningCache::MarkInstancesDirty(int32 PrimitiveIndex)
{
	if (FindPrimitive(PrimitiveIndex) != nullptr)
	{
		DirtyInstancePrimitives.Add(PrimitiveIndex);
	}
}

void FSkinningCache::UpdateInstanceGroups(TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData)
{
	for (int32 PrimitiveIndex : DirtyInstancePrimitives)
	{
		FPrimitive& Primitive = GetPrimitive(PrimitiveIndex);
		const FInstanceSceneDataBuffers* InstanceData = GetInstanceData(PrimitiveIndex);
		const int32 NumInstances = InstanceData ? InstanceData->GetNumInstances() : 0;
		const TArray<uint32>* SkinningData = InstanceData ? &InstanceData->GetReadView().InstanceSkinningData : nullptr;
		const uint32 NumSlots = SlotSets[Primitive.SlotSetIndex]->NumSlots;

		// Instances without skinning data read zero from GPUScene, i.e. slot 0.
		const auto GetGroup = [SkinningData, NumSlots](int32 InstanceIndex)
		{
			const uint32 Slot = (SkinningData && SkinningData->IsValidIndex(InstanceIndex)) ? ((*SkinningData)[InstanceIndex] >> 1) : 0u;
			return FMath::Min(Slot, NumSlots);
		};

		Primitive.SlotOffsets.Reset();
		Primitive.SlotOffsets.SetNumZeroed(NumSlots + 2);

		for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
		{
			++Primitive.SlotOffsets[GetGroup(InstanceIndex) + 1];
		}

		for (int32 GroupIndex = 1; GroupIndex < Primitive.SlotOffsets.Num(); ++GroupIndex)
		{
			Primitive.SlotOffsets[GroupIndex] += Primitive.SlotOffsets[GroupIndex - 1];
		}

		TArray<uint32, TInlineAllocator<64>> WriteOffsets(Primitive.SlotOffsets);
		Primitive.InstanceIndices.SetNumUninitialized(NumInstances, EAllowShrinking::No);

		for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
		{
			Primitive.InstanceIndices[WriteOffsets[GetGroup(InstanceIndex)]++] = uint32(InstanceIndex);
		}

		DirtyFallbackPrimitives.Add(PrimitiveIndex);
	}

	DirtyInstancePrimitives.Reset();
}

void FSkinningCache::UpdateFallbackInstances(FPrimitive& Primitive) const
{
	const FSlotSet& SlotSet = *SlotSets[Primitive.SlotSetIndex];
	const int32 NumSlots = SlotSet.TracedSlots.Num();
	Primitive.StaticPoseInstanceIndices.Reset();

	if (Primitive.SlotOffsets.Num() != NumSlots + 2)
	{
		return;
	}

	for (int32 Slot = 0; Slot <= NumSlots; ++Slot)
	{
		const uint32 First = Primitive.SlotOffsets[Slot];
		const uint32 End = Primitive.SlotOffsets[Slot + 1];

		if (First != End && (Slot == NumSlots || !SlotSet.TracedSlots[Slot].Geometry))
		{
			Primitive.StaticPoseInstanceIndices.Append(MakeArrayView(Primitive.InstanceIndices).Slice(First, End - First));
		}
	}
}

void FSkinningCache::UpdateForScene(FRHICommandListBase& RHICmdList)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const uint32 FrameNumber = GFrameNumberRenderThread;

	// Each phase only touches what the previous ones dirtied. Traced slots moving to their target re-dirty the requests, so an
	// old LOD is released on the next scene update.

	// Targets: every relevant slot competes for the budget, closest first; each slot gets a target LOD or the static fallback.
	{
		const uint64 BudgetBytes = GetRayTracingBudgetBytes();

		TArray<FRayTracingCandidate, SceneRenderingAllocator> Candidates;
		TArray<FRayTracingCandidateSlot, SceneRenderingAllocator> CandidateSlots;
		{
			const int32 GlobalLODBias = GetRayTracingSkeletalMeshLODBias();
			const int32 SkeletalMeshLODBias = GetSkeletalMeshLODBias();

			for (TSparseArray<TUniquePtr<FSlotSet>>::TIterator It(SlotSets); It; ++It)
			{
				FSlotSet& SlotSet = **It;

				if (!SlotSet.bRecentlyGathered)
				{
					continue;
				}

				const int32 NumLODs = SlotSet.CoarsestLOD + 1;
				const int32 MinLOD = SlotSet.GetMinLOD();

				for (TConstSetBitIterator<> BitIt(SlotSet.ProviderActiveSlots); BitIt; ++BitIt)
				{
					const int32 Slot = BitIt.GetIndex();
					FSlotLODState& SlotLOD = SlotSet.SlotLODs[Slot];
					const int32 ScreenSizeLOD = SelectScreenSizeLOD(SlotLOD.ScreenRadiusSquared, SlotSet.ScreenSizes, SlotSet.Hysteresis, SlotLOD.RasterLOD);
					const int32 RasterLOD = FMath::Clamp(FMath::Max(ScreenSizeLOD + SkeletalMeshLODBias, SlotSet.RasterLODFloor), MinLOD, SlotSet.CoarsestLOD);
					SlotLOD.RasterLOD = int8(RasterLOD);

					// LODs without a table cost 0.
					int32 DesiredLOD = SelectRayTracingLOD(RasterLOD, GlobalLODBias, SlotSet.MeshObject->RayTracingMinLOD, MinLOD, NumLODs);

					while (DesiredLOD < SlotSet.CoarsestLOD && SlotSet.CostByLOD[DesiredLOD] == 0)
					{
						++DesiredLOD;
					}

					FRayTracingCandidate& Candidate = Candidates.AddDefaulted_GetRef();
					Candidate.Priority = SlotSet.Priorities[Slot];
					Candidate.DesiredLOD = DesiredLOD;
					Candidate.CoarsestLOD = SlotSet.CoarsestLOD;
					Candidate.ResidentLOD = SlotLOD.AdmittedLOD;
					Candidate.CostByLOD = SlotSet.CostByLOD;
					CandidateSlots.Add({ It.GetIndex(), uint32(Slot) });
				}
			}
		}

		TArray<int32, SceneRenderingAllocator> AdmittedLODs;
		AdmittedLODs.SetNumUninitialized(Candidates.Num());
		const uint64 AdmittedBytes = UE::SkinningCache::AdmitRayTracingSlots(Candidates, BudgetBytes, GetResidentPriorityMargin(), AdmittedLODs);

		{
			TArray<int8, SceneRenderingAllocator> NewAdmittedLODs;
			int32 CandidateIndex = 0;

			// Candidates are in slot set order.
			for (TSparseArray<TUniquePtr<FSlotSet>>::TIterator It(SlotSets); It; ++It)
			{
				FSlotSet& SlotSet = **It;
				NewAdmittedLODs.Init(INDEX_NONE, int32(SlotSet.NumSlots));

				for (; CandidateIndex < CandidateSlots.Num() && CandidateSlots[CandidateIndex].SlotSetIndex == It.GetIndex(); ++CandidateIndex)
				{
					NewAdmittedLODs[CandidateSlots[CandidateIndex].Slot] = int8(AdmittedLODs[CandidateIndex]);
				}

				bool bChanged = false;

				for (int32 Slot = 0; Slot < int32(SlotSet.NumSlots); ++Slot)
				{
					int8& AdmittedLOD = SlotSet.SlotLODs[Slot].AdmittedLOD;

					if (AdmittedLOD != NewAdmittedLODs[Slot])
					{
						AdmittedLOD = NewAdmittedLODs[Slot];
						bChanged = true;
					}
				}

				if (bChanged)
				{
					DirtyRequestSlotSets.Add(It.GetIndex());
				}
			}
		}

		const int32 NumAdmitted = int32(Algo::CountIf(AdmittedLODs, [](int32 LOD) { return LOD != INDEX_NONE; }));
		const int32 NumOverBudget = Candidates.Num() - NumAdmitted;
		CurrentStats.AdmittedBytes = AdmittedBytes;
		CurrentStats.AdmittedSlots = NumAdmitted;
		CurrentStats.OverBudgetSlots = NumOverBudget;
		FMemory::Memzero(CurrentStats.AdmittedSlotsByLOD);

		for (int32 LOD : AdmittedLODs)
		{
			if (LOD != INDEX_NONE && LOD < UE_ARRAY_COUNT(CurrentStats.AdmittedSlotsByLOD))
			{
				++CurrentStats.AdmittedSlotsByLOD[LOD];
			}
		}

		CSV_CUSTOM_STAT(SkinningCache, AdmittedMB, static_cast<float>(double(AdmittedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(SkinningCache, AdmittedSlots, NumAdmitted, ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(SkinningCache, OverBudgetSlots, NumOverBudget, ECsvCustomStatOp::Accumulate);
	}

	// Table slot requests: each LOD table keeps its target slots, and a slot's traced LOD until the target has geometry.
	{
		for (int32 SlotSetIndex : DirtyRequestSlotSets)
		{
			FSlotSet& SlotSet = *SlotSets[SlotSetIndex];
			const int32 MinLOD = SlotSet.GetMinLOD();
			TArray<TBitArray<>, TInlineAllocator<8>> Requested;
			Requested.SetNum(SlotSet.LODTableByLOD.Num());

			for (int32 LODIndex = 0; LODIndex < SlotSet.LODTableByLOD.Num(); ++LODIndex)
			{
				if (SlotSet.LODTableByLOD[LODIndex] != INDEX_NONE)
				{
					Requested[LODIndex].Init(false, int32(SlotSet.NumSlots));
				}
			}

			// Targets only name LODs with a table.
			for (int32 Slot = 0; Slot < int32(SlotSet.NumSlots); ++Slot)
			{
				const FSlotLODState& SlotLOD = SlotSet.SlotLODs[Slot];

				if (SlotLOD.AdmittedLOD == INDEX_NONE)
				{
					continue;
				}

				Requested[SlotLOD.AdmittedLOD][Slot] = true;

				// LOD handoff: the traced LOD stays active until the admitted LOD is built (the traced phase moves it only then), unless it
				// fell below the admission floor (streamed out or about to).
				if (SlotLOD.TracedLOD != INDEX_NONE && SlotLOD.TracedLOD != SlotLOD.AdmittedLOD && SlotLOD.TracedLOD >= MinLOD)
				{
					Requested[SlotLOD.TracedLOD][Slot] = true;
				}
			}

			for (int32 LODIndex = 0; LODIndex < SlotSet.LODTableByLOD.Num(); ++LODIndex)
			{
				const int32 LODTableIndex = SlotSet.LODTableByLOD[LODIndex];

				if (LODTableIndex != INDEX_NONE)
				{
					FRayTracingLODTable& LODTable = *LODTables[LODTableIndex];
					LODTable.SlotTable.SetRequested(Requested[LODIndex]);

					if (LODTable.SlotTable.HasPendingSlotChanges())
					{
						PendingSlotChangeLODTables.Add(LODTableIndex);
					}
				}
			}
		}
		DirtyRequestSlotSets.Reset();
	}

	// Slot changes: requested slots get a vertex block and a BLAS, the others retire them; failed activations retry later.
	for (auto It = PendingSlotChangeLODTables.CreateIterator(); It; ++It)
	{
		const int32 LODTableIndex = *It;
		FRayTracingLODTable& LODTable = *LODTables[LODTableIndex];
		bool bBuiltSlotsChanged = false;
		int32 NumActivated = 0;
		int32 NumDeactivated = 0;

		const auto CreateGeometry = [this, &RHICmdList, &LODTable](uint32 Slot, const FSkinningCacheBlock& Block) -> int32
		{
			const uint64 BytesBefore = LODTable.Geometries.GetBytes();
			const int32 Payload = LODTable.Geometries.Create(RHICmdList, LODTable.GeometryTemplate, VertexPages.GetBuffer(Block.PageIndex), Block.Offset, LODTable.LODIndex, Slot);
			TotalGeometryBytes += LODTable.Geometries.GetBytes() - BytesBefore;
			return Payload;
		};

		LODTable.SlotTable.ApplyRequested(RHICmdList, VertexPages, GFrameNumberRenderThread, CreateGeometry,
			[&NumActivated](uint32 Slot, bool bReusedPayload)
			{
				// Activated slots start unbuilt: a reused BLAS still holds its previous slot's vertices.
				++NumActivated;
			},
			[this, &LODTable, &bBuiltSlotsChanged, &NumDeactivated](uint32 Slot)
			{
				++NumDeactivated;
				bBuiltSlotsChanged |= LODTable.SlotGeometry[Slot].Geometry != nullptr;
				ResetSlot(LODTable, Slot);
			});

		if (NumActivated > 0 || NumDeactivated > 0)
		{
			LODTable.PageBuffers.Reset();
			for (const FSkinningCacheSlotTable::FPageUse& PageUse : LODTable.SlotTable.GetPageUses())
			{
				LODTable.PageBuffers.Add(VertexPages.GetPooledBuffer(PageUse.PageIndex));
			}

			DirtyTracedSlotSets.Add(LODTable.SlotSetIndex);
		}

		if (LODTable.SlotTable.HasPendingSlotChanges() && !bReportedAllocationFailure)
		{
			bReportedAllocationFailure = true;
			UE_LOGF(LogRenderer, Warning, "Skinning cache: failed to allocate %u bytes of vertex storage or a BLAS; affected slots use static ray tracing geometry and are retried with a backoff of up to %u frames.", LODTable.SlotTable.GetBlockSize(), FSkinningCacheSlotTable::MaxActivationBackoff);
		}

		if (bBuiltSlotsChanged)
		{
			DirtyTracedSlotSets.Add(LODTable.SlotSetIndex);
		}

		if (!LODTable.SlotTable.HasPendingSlotChanges())
		{
			It.RemoveCurrent();
		}
	}

	// Storage release: removed tables, idle retired block/BLAS pairs (all of them over the budget), then empty pages.
	if (LastReleaseFrame != FrameNumber)
	{
		LastReleaseFrame = FrameNumber;

		for (int32 Index = RemovedLODTables.Num() - 1; Index >= 0; --Index)
		{
			if (RemovedLODTables[Index].RemovedFrame != FrameNumber)
			{
				FRayTracingLODTable& LODTable = *RemovedLODTables[Index].LODTable;
				LODTable.SlotTable.ReleaseRetired(VertexPages, FrameNumber, 0, true, [this, &LODTable](int32 Payload)
				{
					TotalGeometryBytes -= LODTable.Geometries.Release(Payload);
				});
				RemovedLODTables.RemoveAtSwap(Index, EAllowShrinking::No);
			}
		}

		// Retired pairs are only kept for reuse. This checks real memory (including LOD handoffs and retired pairs), not admitted bytes:
		// over the budget they all go (pairs retired this frame may still be referenced).
		const uint64 BudgetBytes = GetRayTracingBudgetBytes();
		const bool bOverBudget = BudgetBytes > 0 && VertexPages.GetAllocator().GetUsedBytes() + TotalGeometryBytes > BudgetBytes;
		const uint32 IdleFrames = bOverBudget ? 0u : uint32(FMath::Max(GSkinningCacheRayTracingPageIdleFrames, 0));

		for (TUniquePtr<FRayTracingLODTable>& LODTablePtr : LODTables)
		{
			FRayTracingLODTable& LODTable = *LODTablePtr;
			LODTable.SlotTable.ReleaseRetired(VertexPages, FrameNumber, IdleFrames, false, [this, &LODTable](int32 Payload)
			{
				TotalGeometryBytes -= LODTable.Geometries.Release(Payload);
			});
		}

		// After the pairs, whose blocks keep their pages in use.
		VertexPages.Tick();
	}

	// Initial builds: unbuilt slots in priority order under the triangle cap, exposed now and built by this render's update pass.
	{
		// Unbuilt: RemoveSlots dropped slots that went away.
		for (const FSlotRef& Ref : InitialBuilds->GetSlots())
		{
			FRayTracingLODTable& LODTable = *LODTables[Ref.LODTableIndex];
			checkSlow(!LODTable.BuiltBits[Ref.Slot]);
			LODTable.SlotGeometry[Ref.Slot].Geometry = nullptr;
			DirtyTracedSlotSets.Add(LODTable.SlotSetIndex);
		}

		TArray<FBuildSelectionInput, SceneRenderingAllocator> Inputs;
		GetBuildSelectionInputs(false, Inputs);
		InitialBuilds->Select(Inputs, uint64(FMath::Max(GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame, 0)), GFrameCounterRenderThread);

		// The render's update pass builds them before its TLAS.
		for (const FSlotRef& Ref : InitialBuilds->GetSlots())
		{
			FRayTracingLODTable& LODTable = *LODTables[Ref.LODTableIndex];
			LODTable.SlotGeometry[Ref.Slot].Geometry = &LODTable.Geometries.Get(LODTable.SlotTable.GetSlot(Ref.Slot).Payload);
			DirtyTracedSlotSets.Add(LODTable.SlotSetIndex);
		}
	}

	// Traced slots: each slot shows its target once it has geometry, else keeps its traced LOD; publishes what views return.
	{
		for (int32 SlotSetIndex : DirtyTracedSlotSets)
		{
			FSlotSet& SlotSet = *SlotSets[SlotSetIndex];
			const int32 MinLOD = SlotSet.GetMinLOD();
			bool bTracedChanged = false;

			const auto GetSlotGeometry = [this, &SlotSet](int32 LODIndex, int32 Slot) -> const FRayTracingGeometry*
			{
				return LODIndex != INDEX_NONE ? LODTables[SlotSet.LODTableByLOD[LODIndex]]->SlotGeometry[Slot].Geometry : nullptr;
			};

			const auto IsSlotBuilt = [this, &SlotSet](int32 LODIndex, int32 Slot)
			{
				return LODIndex != INDEX_NONE && LODTables[SlotSet.LODTableByLOD[LODIndex]]->BuiltBits[Slot];
			};

			for (int32 Slot = 0; Slot < int32(SlotSet.NumSlots); ++Slot)
			{
				FSlotLODState& SlotLOD = SlotSet.SlotLODs[Slot];
				int32 TracedLOD = SlotLOD.TracedLOD;

				// An older LOD keeps tracing until the admitted LOD is built: a pending build is only committed by a render, and an
				// uncommitted one is dropped on the next scene update. LODs below the admission floor (streamed out or about to) are not kept.
				const bool bOlderLODUsable = TracedLOD != INDEX_NONE && TracedLOD != SlotLOD.AdmittedLOD && TracedLOD >= MinLOD && GetSlotGeometry(TracedLOD, Slot);

				if (GetSlotGeometry(SlotLOD.AdmittedLOD, Slot) && (IsSlotBuilt(SlotLOD.AdmittedLOD, Slot) || !bOlderLODUsable))
				{
					TracedLOD = SlotLOD.AdmittedLOD;
				}
				else if (!bOlderLODUsable)
				{
					TracedLOD = INDEX_NONE;
				}

				bTracedChanged |= TracedLOD != SlotLOD.TracedLOD;
				SlotLOD.TracedLOD = int8(TracedLOD);

				FSkinningRayTracingSlot& Traced = SlotSet.TracedSlots[Slot];
				Traced = FSkinningRayTracingSlot();

				if (TracedLOD != INDEX_NONE)
				{
					const FRayTracingLODTable& LODTable = *LODTables[SlotSet.LODTableByLOD[TracedLOD]];
					Traced.Geometry = LODTable.SlotGeometry[Slot].Geometry;
					Traced.VertexFactoryUniformBuffer = LODTable.UniformBuffer.GetReference();
					Traced.LODIndex = TracedLOD;
				}
			}

			SlotSet.PageBuffers.Reset();
			for (int32 LODTableIndex : SlotSet.LODTableByLOD)
			{
				if (LODTableIndex != INDEX_NONE)
				{
					for (FRDGPooledBuffer* PageBuffer : LODTables[LODTableIndex]->PageBuffers)
					{
						SlotSet.PageBuffers.AddUnique(PageBuffer);
					}
				}
			}

			for (int32 PrimitiveIndex : SlotSet.Primitives)
			{
				DirtyFallbackPrimitives.Add(PrimitiveIndex);
			}

			// A target exposed in place of the traced LOD releases the traced LOD's request.
			if (bTracedChanged)
			{
				DirtyRequestSlotSets.Add(SlotSetIndex);
			}
		}
		DirtyTracedSlotSets.Reset();
	}

	// Fallback instances and stats.
	for (int32 PrimitiveIndex : DirtyFallbackPrimitives)
	{
		UpdateFallbackInstances(GetPrimitive(PrimitiveIndex));
	}
	DirtyFallbackPrimitives.Reset();

	uint64 TotalActiveSlots = 0;
	for (const TUniquePtr<FRayTracingLODTable>& LODTable : LODTables)
	{
		TotalActiveSlots += LODTable->SlotTable.GetNumActiveSlots();
	}

	const uint64 PageBytes = VertexPages.GetAllocator().GetPageBytes();
	CurrentStats.PageBytes = PageBytes;
	CurrentStats.BLASBytes = TotalGeometryBytes;
	CurrentStats.ActiveSlots = int64(TotalActiveSlots);
	CurrentStats.BuiltSlots = int64(TotalBuiltSlots);
	CurrentStats.FallbackInstances = 0;
	CurrentStats.PriorityViews = Algo::CountIf(ViewSnapshots, [](const FViewSnapshot& View) { return View.bRayTraced; });

	for (const FPrimitive& Primitive : Primitives)
	{
		CurrentStats.FallbackInstances += Primitive.StaticPoseInstanceIndices.Num();
	}

	ReportStats(CurrentStats);

#if !UE_BUILD_SHIPPING
	if (GSkinningCacheAudit)
	{
		Audit();
	}
#endif
}

void FSkinningCache::GetBuildSelectionInputs(bool bWithGatherState, TArray<FBuildSelectionInput, SceneRenderingAllocator>& OutInputs) const
{
	// LastUpdatedFrame's clock.
	const uint32 FrameNumber = uint32(GFrameCounterRenderThread);
	OutInputs.SetNum(LODTables.GetMaxIndex());

	for (TSparseArray<TUniquePtr<FRayTracingLODTable>>::TConstIterator It(LODTables); It; ++It)
	{
		const FRayTracingLODTable& LODTable = **It;
		const FSlotSet& SlotSet = *SlotSets[LODTable.SlotSetIndex];
		FBuildSelectionInput& Slots = OutInputs[It.GetIndex()];
		Slots.ActiveBits = &LODTable.SlotTable.GetActiveBits();
		Slots.BuiltBits = &LODTable.BuiltBits;
		Slots.NumTrianglesPerSlot = LODTable.NumTrianglesPerSlot;
		Slots.SlotPriorities = &SlotSet.Priorities;

		Slots.bGatheredThisFrame = bWithGatherState && Algo::AnyOf(SlotSet.Primitives, [this, FrameNumber](int32 PrimitiveIndex)
		{
			return LastGatheredFrames[PrimitiveIndex] == FrameNumber;
		});
	}
}

void FSkinningCache::GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits)
{
	using namespace UE::SkinningCache;

	NumRefitRequests = 0;

	if (LODTables.IsEmpty())
	{
		return;
	}

	TArray<FBuildSelectionInput, SceneRenderingAllocator> Inputs;
	GetBuildSelectionInputs(true, Inputs);

	// Earlier renders of the frame already updated these.
	FSlotRefArray Refits;
	const int32 NumDuplicates = SelectRayTracingRefitCandidates(Inputs, [this](const FSlotRef& Ref)
	{
		const FRayTracingLODTable& LODTable = *LODTables[Ref.LODTableIndex];
		return LODTable.Geometries.Get(LODTable.SlotTable.GetSlot(Ref.Slot).Payload).LastUpdatedFrame == GFrameCounterRenderThread;
	}, Refits);

	const auto AddRequests = [this](TConstArrayView<FSlotRef> Slots, TArray<FRayTracingExternalUpdateRequest>& OutRequests)
	{
		OutRequests.Reserve(OutRequests.Num() + Slots.Num());

		for (const FSlotRef& Ref : Slots)
		{
			FRayTracingLODTable& LODTable = *LODTables[Ref.LODTableIndex];

			// A slot shared across the scene has no view distance.
			FRayTracingExternalUpdateRequest& Request = OutRequests.AddDefaulted_GetRef();
			Request.Geometry = &LODTable.Geometries.Get(LODTable.SlotTable.GetSlot(Ref.Slot).Payload);
			Request.Priority = 0.5f;
			Request.UserData = PackSlotRef(Ref);
		}
	};

	AddRequests(InitialBuilds->GetSlots(), OutBuilds);
	AddRequests(Refits, OutRefits);
	NumRefitRequests = uint32(Refits.Num());

	INC_DWORD_STAT_BY(STAT_SkinningCache_RefitCandidates, Refits.Num());
	INC_DWORD_STAT_BY(STAT_SkinningCache_DuplicateUpdatesSkipped, NumDuplicates);
	CSV_CUSTOM_STAT(SkinningCache, RefitCandidates, Refits.Num(), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, DuplicateUpdatesSkipped, NumDuplicates, ECsvCustomStatOp::Accumulate);
}

void FSkinningCache::AddDispatchPasses(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags, const TRDGUniformBufferRef<FSceneUniformParameters>& SceneUniformBuffer,
	TConstArrayView<FRayTracingExternalUpdateRequest> BuildRequests,
	TConstArrayView<FRayTracingExternalUpdateRequest> GrantedRefitRequests, TArray<FRDGBufferRef, SceneRenderingAllocator>& OutBuildInputs)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const TConstArrayView<FSlotRef> Builds = InitialBuilds->GetSlots();
	checkf(BuildRequests.Num() == Builds.Num(), TEXT("The dynamic geometry manager builds every requested initial build."));

	FSlotRefArray Refits;
	Refits.Reserve(GrantedRefitRequests.Num());

	for (const FRayTracingExternalUpdateRequest& Request : GrantedRefitRequests)
	{
		Refits.Add(UnpackSlotRef(Request.UserData));
	}

	// Skipped refits write nothing, so their BLAS stays consistent.
	if (!Builds.IsEmpty() || !Refits.IsEmpty())
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningCache, "SkinningCache");

		FSlotRefArray Slots;
		TArray<FSkinDispatch, SceneRenderingAllocator> SkinDispatches;
		MakeSkinDispatches(Builds, Refits, [this](const FSlotRef& Ref)
		{
			const FRayTracingLODTable& LODTable = *LODTables[Ref.LODTableIndex];
			return LODTable.SlotTable.GetSlot(Ref.Slot).Block.PageIndex;
		}, Slots, SkinDispatches);

		TArray<FBoundSkinDispatch, FRDGArrayAllocator>& Dispatches = *GraphBuilder.AllocObject<TArray<FBoundSkinDispatch, FRDGArrayAllocator>>();
		TArray<uint32, FRDGArrayAllocator>& SlotList = *GraphBuilder.AllocObject<TArray<uint32, FRDGArrayAllocator>>();
		TMap<int32, FRDGBufferRef, TInlineSetAllocator<8>> RegisteredPages;
		FSkinningCacheSkinPassParameters* SkinPassParameters = GraphBuilder.AllocParameters<FSkinningCacheSkinPassParameters>();

		Dispatches.Reserve(SkinDispatches.Num());
		SlotList.Reserve(Slots.Num() * 2);

		for (const FSkinDispatch& SkinDispatch : SkinDispatches)
		{
			const FRayTracingLODTable& LODTable = *LODTables[SkinDispatch.LODTableIndex];
			FRDGBufferRef& PageBuffer = RegisteredPages.FindOrAdd(SkinDispatch.PageIndex);

			if (!PageBuffer)
			{
				PageBuffer = GraphBuilder.RegisterExternalBuffer(VertexPages.GetPooledBuffer(SkinDispatch.PageIndex));
				SkinPassParameters->Outputs.Emplace(PageBuffer, ERHIAccess::UAVCompute);
				OutBuildInputs.Add(PageBuffer);
			}

			// The slot set's primitive list can change before the pass executes, so capture the header owner now.
			Dispatches.Add({ &LODTable, VertexPages.GetUAV(SkinDispatch.PageIndex), uint32(SlotSets[LODTable.SlotSetIndex]->Primitives[0]), uint32(SkinDispatch.FirstSlot), uint32(SkinDispatch.NumSlots) });

			for (const FSlotRef& Ref : MakeArrayView(Slots).Slice(SkinDispatch.FirstSlot, SkinDispatch.NumSlots))
			{
				SlotList.Add(Ref.Slot);
				SlotList.Add(LODTable.SlotTable.GetSlot(Ref.Slot).Block.Offset / sizeof(uint32));
			}
		}

		SkinPassParameters->Scene = SceneUniformBuffer;
		SkinPassParameters->SlotList = GraphBuilder.CreateSRV(
			CreateUploadBuffer(GraphBuilder, TEXT("SkinningCache.SlotList"), MakeConstArrayView(SlotList), ERDGInitialDataFlags::NoCopy),
			PF_R32_UINT);

		TShaderMapRef<FSkinningCacheSkinCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("Skin (%d slots)", Slots.Num()),
			SkinPassParameters,
			ComputePassFlags | ERDGPassFlags::NeverCull,
			[SkinPassParameters, ComputeShader, &Dispatches](FRHIComputeCommandList& RHICmdList)
		{
			FSkinningCacheSkinCS::FParameters Parameters;
			Parameters.Scene = SkinPassParameters->Scene;
			Parameters.SlotList = SkinPassParameters->SlotList->GetRHI();

			for (const FBoundSkinDispatch& Dispatch : Dispatches)
			{
				const FRayTracingLODTable& LODTable = *Dispatch.LODTable;
				Parameters.SourcePositions = LODTable.SourcePositions;
				Parameters.SourceTangents = LODTable.SourceTangents;
				Parameters.Weights = LODTable.Weights;
				Parameters.WeightLookup = LODTable.WeightLookup;
				Parameters.OutVertices = Dispatch.OutputUAV;
				Parameters.PrimitiveIndex = Dispatch.PrimitiveIndex;
				Parameters.NumVertices = LODTable.NumVertices;
				Parameters.WeightStride = LODTable.WeightStride;
				Parameters.MaxInfluences = LODTable.MaxInfluences;
				Parameters.WeightIndexSize = LODTable.WeightIndexSize;
				Parameters.WeightSize = LODTable.WeightSize;
				Parameters.bVariableInfluences = LODTable.bVariableInfluences ? 1u : 0u;

				const uint32 NumVertexGroups = FMath::DivideAndRoundUp(LODTable.NumVertices, FSkinningCacheSkinCS::ThreadGroupSize);
				const uint32 MaxSlotsPerDispatch = uint32(GRHIMaxDispatchThreadGroupsPerDimension.Y);

				for (uint32 FirstSlot = 0; FirstSlot < Dispatch.NumSlots; FirstSlot += MaxSlotsPerDispatch)
				{
					Parameters.SlotListOffset = Dispatch.SlotListOffset + FirstSlot;

					const FIntVector GroupCount(NumVertexGroups, FMath::Min(Dispatch.NumSlots - FirstSlot, MaxSlotsPerDispatch), 1);
					FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, GroupCount);
				}
			}
		});
	}

	uint64 NumInitialBuildTriangles = 0;
	for (const FSlotRef& Ref : Builds)
	{
		FRayTracingLODTable& LODTable = *LODTables[Ref.LODTableIndex];
		NumInitialBuildTriangles += LODTable.NumTrianglesPerSlot;
		check(LODTable.SlotGeometry[Ref.Slot].Geometry == &LODTable.Geometries.Get(LODTable.SlotTable.GetSlot(Ref.Slot).Payload));
		LODTable.BuiltBits[Ref.Slot] = true;
		++TotalBuiltSlots;

		// A built admitted LOD replaces the older traced LOD on the next scene update.
		DirtyTracedSlotSets.Add(LODTable.SlotSetIndex);
	}

	InitialBuilds->Commit(GFrameCounterRenderThread);

	const int32 NumSkipped = int32(NumRefitRequests) - Refits.Num();
	INC_DWORD_STAT_BY(STAT_SkinningCache_InitialBuildTriangles, NumInitialBuildTriangles);
	INC_DWORD_STAT_BY(STAT_SkinningCache_RefitsGranted, Refits.Num());
	INC_DWORD_STAT_BY(STAT_SkinningCache_RefitsSkipped, NumSkipped);
	CSV_CUSTOM_STAT(SkinningCache, InitialBuildTriangles, int32(NumInitialBuildTriangles), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, RefitsGranted, Refits.Num(), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, RefitsSkipped, NumSkipped, ECsvCustomStatOp::Accumulate);
}

FSkinningRayTracingView FSkinningCache::GetRayTracingView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const
{
	const FPrimitive* Primitive = FindPrimitive(PrimitiveIndex);

	if (!Primitive || Primitive->MeshObject != MeshObject)
	{
		return {};
	}

	const FSlotSet& SlotSet = *SlotSets[Primitive->SlotSetIndex];

	if (Primitive->SlotOffsets.Num() != SlotSet.TracedSlots.Num() + 2)
	{
		return {};
	}

	LastGatheredFrames[PrimitiveIndex] = uint32(GFrameCounterRenderThread);

	FSkinningRayTracingView View;
	View.Slots = SlotSet.TracedSlots;
	View.InstanceIndices = Primitive->InstanceIndices;
	View.SlotOffsets = Primitive->SlotOffsets;
	View.StaticPoseInstanceIndices = Primitive->StaticPoseInstanceIndices;
	View.VertexBuffers = SlotSet.PageBuffers;
	View.StaticPoseLODIndex = SlotSet.CoarsestLOD;
	return View;
}

TUniquePtr<FSkinningCache::FRayTracingLODTable> FSkinningCache::CreateLODTable(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, int32 LODIndex, ECreateResult& OutResult) const
{
	using namespace UE::SkinningCache::Private;

	OutResult = ECreateResult::Unsupported;

	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();

	// Transforms are laid out by the unified bone map, which is the only layout valid for a LOD other than the rendered one.
	if (!RenderData.LODRenderData.IsValidIndex(LODIndex) || RenderData.LODRenderData[LODIndex].GetNumVertices() == 0 || !RenderData.HasUnifiedBoneMap())
	{
		return nullptr;
	}

	const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[LODIndex];
	const FVertexFactory* VertexFactory = MeshObject.GetStaticSkinVertexFactory(LODIndex, 0, ESkinVertexFactoryMode::RayTracing);

	if (!VertexFactory || VertexFactory->GetType() != &FLocalVertexFactory::StaticType)
	{
		return nullptr;
	}

	const FLocalVertexFactory& LocalVertexFactory = *static_cast<const FLocalVertexFactory*>(VertexFactory);
	const FSkinWeightDataVertexBuffer* WeightData = LODData.SkinWeightVertexBuffer.GetDataVertexBuffer();
	FRHIShaderResourceView* SourcePositions = LODData.StaticVertexBuffers.PositionVertexBuffer.GetSRV();
	FRHIShaderResourceView* SourceTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetTangentsSRV();
	const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();

	const bool bVariableInfluences = LODData.SkinWeightVertexBuffer.GetVariableBonesPerVertex();
	FRHIShaderResourceView* WeightLookup = bVariableInfluences ? LODData.SkinWeightVertexBuffer.GetLookupVertexBuffer()->GetSRV() : nullptr;

	if (!LocalVertexFactory.IsInitialized() || !WeightData->VertexBufferRHI || !SourcePositions || !SourceTangents || !IndexBuffer || !IndexBuffer->IndexBufferRHI || (bVariableInfluences && !WeightLookup))
	{
		OutResult = ECreateResult::NotReady;
		return nullptr;
	}

	const uint32 NumVertices = LODData.GetNumVertices();
	TUniquePtr<FRayTracingLODTable> LODTable = MakeUnique<FRayTracingLODTable>(Align(NumVertices * uint32(sizeof(FSkinningCacheVertex)), FSkinningCacheBlockAllocator::Alignment));
	LODTable->LODIndex = LODIndex;
	LODTable->NumVertices = NumVertices;
	LODTable->SourcePositions = SourcePositions;
	LODTable->SourceTangents = SourceTangents;
	LODTable->bVariableInfluences = bVariableInfluences;
	LODTable->WeightStride = LODData.SkinWeightVertexBuffer.GetConstantInfluencesVertexStride();
	LODTable->MaxInfluences = LODData.SkinWeightVertexBuffer.GetMaxBoneInfluences();
	LODTable->WeightIndexSize = LODData.SkinWeightVertexBuffer.GetBoneIndexByteSize();
	LODTable->WeightSize = LODData.SkinWeightVertexBuffer.GetBoneWeightByteSize();

	// A byte view lets one shader path decode both constant and variable influence layouts.
	LODTable->Weights = RHICmdList.CreateShaderResourceView(
		WeightData->VertexBufferRHI,
		FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(PF_R8_UINT));

	LODTable->WeightLookup = WeightLookup ? WeightLookup : LODTable->Weights.GetReference();

	FRayTracingGeometryInitializer& Initializer = LODTable->GeometryTemplate;
	Initializer.IndexBuffer = IndexBuffer->IndexBufferRHI;
	Initializer.IndexBufferStride = LODData.MultiSizeIndexContainer.GetDataTypeSize();
	Initializer.GeometryType = RTGT_Triangles;
	Initializer.bFastBuild = true;
	Initializer.bAllowUpdate = true;
	Initializer.bAllowCompaction = false;
	Initializer.OwnerName = RenderData.OwnerName;

	for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
	{
		FRayTracingGeometrySegment& Segment = Initializer.Segments.AddDefaulted_GetRef();
		Segment.VertexBufferElementType = VET_Float3;
		Segment.VertexBufferStride = sizeof(FSkinningCacheVertex);
		Segment.MaxVertices = NumVertices;
		Segment.FirstPrimitive = Section.BaseIndex / 3;
		Segment.NumPrimitives = Section.NumTriangles;
		Segment.bEnabled = !Section.bDisabled && Section.bVisibleInRayTracing;
		Initializer.TotalPrimitiveCount += Section.NumTriangles;
	}

	if (Initializer.TotalPrimitiveCount == 0)
	{
		return nullptr;
	}

	LODTable->NumTrianglesPerSlot = Initializer.TotalPrimitiveCount;

	// The size query needs vertex buffers; the source positions have the same count and format as the skinned ones.
	FRayTracingGeometryInitializer SizeInitializer = Initializer;
	for (FRayTracingGeometrySegment& Segment : SizeInitializer.Segments)
	{
		Segment.VertexBuffer = LODData.StaticVertexBuffers.PositionVertexBuffer.VertexBufferRHI;
		Segment.VertexBufferStride = sizeof(FVector3f);
	}
	LODTable->BytesPerSlot = LODTable->SlotTable.GetBlockSize() + RHICalcRayTracingGeometrySize(SizeInitializer).ResultSize;

	FLocalVertexFactoryUniformShaderParameters UniformParameters;
	GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);
	UniformParameters.Flags |= static_cast<uint32>(ELocalVertexFactoryFlags::TangentsInHitGroupVertexBuffer);
	LODTable->UniformBuffer = TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);

	OutResult = ECreateResult::Created;
	return LODTable;
}

#if !UE_BUILD_SHIPPING

void FSkinningCache::Audit() const
{
	using namespace UE::SkinningCache::Private;

	TArray<FString> Errors;
	VertexPages.GetAllocator().Validate(Errors);

	// Traced = built + pending initial builds, which must be active and unbuilt.
	TSet<uint64> PendingSlots;
	for (const FSlotRef& Ref : InitialBuilds->GetSlots())
	{
		const FRayTracingLODTable* LODTable = LODTables.IsValidIndex(Ref.LODTableIndex) ? LODTables[Ref.LODTableIndex].Get() : nullptr;

		if (!LODTable || Ref.Slot >= LODTable->SlotTable.GetNumSlots() || !LODTable->SlotTable.IsActive(Ref.Slot) || LODTable->BuiltBits[Ref.Slot])
		{
			Errors.Add(FString::Printf(TEXT("pending initial build (LOD table %d, slot %u) is not an active unbuilt slot"), Ref.LODTableIndex, Ref.Slot));
		}

		bool bAlreadyPending = false;
		PendingSlots.Add((uint64(uint32(Ref.LODTableIndex)) << 32) | Ref.Slot, &bAlreadyPending);

		if (bAlreadyPending)
		{
			Errors.Add(FString::Printf(TEXT("pending initial build (LOD table %d, slot %u) is listed twice"), Ref.LODTableIndex, Ref.Slot));
		}
	}

	uint64 UsedBytes = 0;
	uint64 NumBuiltSlots = 0;
	uint64 NumSlots = 0;
	uint64 GeometryBytes = 0;

	for (TSparseArray<TUniquePtr<FRayTracingLODTable>>::TConstIterator It(LODTables); It; ++It)
	{
		const FRayTracingLODTable& LODTable = **It;
		const int32 LODTableIndex = It.GetIndex();
		const FSkinningCacheSlotTable& SlotTable = LODTable.SlotTable;
		const auto AddError = [&Errors, LODTableIndex](const FString& Message)
		{
			Errors.Add(FString::Printf(TEXT("LOD table %d: %s"), LODTableIndex, *Message));
		};

		TArray<FString> TableErrors;
		if (!SlotTable.Validate(TableErrors))
		{
			for (const FString& Error : TableErrors)
			{
				AddError(Error);
			}
		}

		if (LODTable.SlotGeometry.Num() != int32(SlotTable.GetNumSlots()) || LODTable.BuiltBits.Num() != int32(SlotTable.GetNumSlots()))
		{
			AddError(FString::Printf(TEXT("view slots %d / built bits %d for %u slots"), LODTable.SlotGeometry.Num(), LODTable.BuiltBits.Num(), SlotTable.GetNumSlots()));
			continue;
		}

		const auto CheckGeometry = [&](int32 Payload, const FSkinningCacheBlock& Block, const TCHAR* What)
		{
			if (!LODTable.Geometries.IsValidIndex(Payload))
			{
				AddError(FString::Printf(TEXT("%s has no BLAS (payload %d)"), What, Payload));
				return;
			}

			for (const FRayTracingGeometrySegment& Segment : LODTable.Geometries.Get(Payload).GetInitializer().Segments)
			{
				if (Segment.VertexBuffer != VertexPages.GetBuffer(Block.PageIndex) || Segment.VertexBufferOffset != Block.Offset)
				{
					AddError(FString::Printf(TEXT("%s BLAS does not point at its block (page %d, offset %u vs %u)"), What, Block.PageIndex, Segment.VertexBufferOffset, Block.Offset));
					break;
				}
			}
		};

		for (uint32 Slot = 0; Slot < SlotTable.GetNumSlots(); ++Slot)
		{
			const bool bActive = SlotTable.IsActive(Slot);
			const bool bBuilt = LODTable.BuiltBits[Slot];
			const FRayTracingGeometry* ViewGeometry = LODTable.SlotGeometry[Slot].Geometry;

			if (bBuilt && !bActive)
			{
				AddError(FString::Printf(TEXT("slot %u is built but inactive"), Slot));
			}

			if (bActive)
			{
				const FSkinningCacheSlotTable::FSlot& SlotData = SlotTable.GetSlot(Slot);
				CheckGeometry(SlotData.Payload, SlotData.Block, *FString::Printf(TEXT("slot %u"), Slot));
				UsedBytes += SlotData.Block.Size;

				const bool bPending = PendingSlots.Contains((uint64(uint32(LODTableIndex)) << 32) | Slot);
				const FRayTracingGeometry* Expected = (bBuilt || bPending) && LODTable.Geometries.IsValidIndex(SlotData.Payload) ? &LODTable.Geometries.Get(SlotData.Payload) : nullptr;
				if (ViewGeometry != Expected)
				{
					AddError(FString::Printf(TEXT("slot %u view geometry does not match its exposure (built %d, pending %d)"), Slot, bBuilt ? 1 : 0, bPending ? 1 : 0));
				}
			}
			else if (ViewGeometry)
			{
				AddError(FString::Printf(TEXT("inactive slot %u has view geometry"), Slot));
			}

			NumBuiltSlots += bBuilt ? 1 : 0;
		}

		for (const FSkinningCacheSlotTable::FRetiredPair& Pair : SlotTable.GetRetiredPairs())
		{
			CheckGeometry(Pair.Payload, Pair.Block, TEXT("retired pair"));
			UsedBytes += Pair.Block.Size;
		}

		if (LODTable.Geometries.Num() != int32(SlotTable.GetNumActiveSlots()) + SlotTable.GetRetiredPairs().Num())
		{
			AddError(FString::Printf(TEXT("%d BLASes for %u active slots and %d retired pairs"), LODTable.Geometries.Num(), SlotTable.GetNumActiveSlots(), SlotTable.GetRetiredPairs().Num()));
		}

		if (LODTable.PageBuffers.Num() != SlotTable.GetPageUses().Num())
		{
			AddError(FString::Printf(TEXT("%d page buffers for %d pages in use"), LODTable.PageBuffers.Num(), SlotTable.GetPageUses().Num()));
		}

		if (!SlotSets.IsValidIndex(LODTable.SlotSetIndex) || !SlotSets[LODTable.SlotSetIndex]->LODTableByLOD.IsValidIndex(LODTable.LODIndex) || SlotSets[LODTable.SlotSetIndex]->LODTableByLOD[LODTable.LODIndex] != LODTableIndex)
		{
			AddError(FString::Printf(TEXT("not registered with its slot set %d at LOD %d"), LODTable.SlotSetIndex, LODTable.LODIndex));
		}

		NumSlots += SlotTable.GetNumSlots();
		GeometryBytes += LODTable.Geometries.GetBytes();
	}

	for (TSparseArray<TUniquePtr<FSlotSet>>::TConstIterator It(SlotSets); It; ++It)
	{
		const FSlotSet& SlotSet = **It;
		const int32 SlotSetIndex = It.GetIndex();
		const auto AddError = [&Errors, SlotSetIndex](const FString& Message)
		{
			Errors.Add(FString::Printf(TEXT("slot set %d: %s"), SlotSetIndex, *Message));
		};

		if (SlotSet.TracedSlots.Num() != int32(SlotSet.NumSlots) || SlotSet.SlotLODs.Num() != int32(SlotSet.NumSlots) || SlotSet.LODTableByLOD[SlotSet.CoarsestLOD] == INDEX_NONE)
		{
			AddError(FString::Printf(TEXT("%d traced slots / %d LOD states for %u slots, coarsest LOD table %d"), SlotSet.TracedSlots.Num(), SlotSet.SlotLODs.Num(), SlotSet.NumSlots, SlotSet.LODTableByLOD[SlotSet.CoarsestLOD]));
			continue;
		}

		for (int32 Slot = 0; Slot < int32(SlotSet.NumSlots); ++Slot)
		{
			const int32 AdmittedLOD = SlotSet.SlotLODs[Slot].AdmittedLOD;
			const int32 TracedLOD = SlotSet.SlotLODs[Slot].TracedLOD;
			const FRayTracingGeometry* Expected = TracedLOD != INDEX_NONE ? LODTables[SlotSet.LODTableByLOD[TracedLOD]]->SlotGeometry[Slot].Geometry : nullptr;

			if (!DirtyTracedSlotSets.Contains(SlotSetIndex) && SlotSet.TracedSlots[Slot].Geometry != Expected)
			{
				AddError(FString::Printf(TEXT("slot %d exposes geometry that is not its shown LOD %d's"), Slot, TracedLOD));
			}

			if (AdmittedLOD != INDEX_NONE && !SlotSet.ProviderActiveSlots[Slot])
			{
				AddError(FString::Printf(TEXT("slot %d is admitted but not animated"), Slot));
			}

			for (int32 LODIndex = 0; LODIndex <= SlotSet.CoarsestLOD; ++LODIndex)
			{
				const int32 LODTableIndex = SlotSet.LODTableByLOD[LODIndex];
				const bool bAllowed = LODIndex == AdmittedLOD || (LODIndex == TracedLOD && AdmittedLOD != INDEX_NONE);

				if (LODTableIndex != INDEX_NONE && !bAllowed && LODTables[LODTableIndex]->SlotTable.IsActive(uint32(Slot)) && !PendingSlotChangeLODTables.Contains(LODTableIndex) && !DirtyRequestSlotSets.Contains(SlotSetIndex))
				{
					AddError(FString::Printf(TEXT("slot %d is active at LOD %d (target %d, shown %d)"), Slot, LODIndex, AdmittedLOD, TracedLOD));
				}
			}
		}

		for (int32 PrimitiveIndex : SlotSet.Primitives)
		{
			const FPrimitive& Primitive = GetPrimitive(PrimitiveIndex);

			if (Primitive.SlotSetIndex != SlotSetIndex)
			{
				AddError(FString::Printf(TEXT("primitive %d points at slot set %d"), PrimitiveIndex, Primitive.SlotSetIndex));
			}

			if (DirtyInstancePrimitives.Contains(PrimitiveIndex) || Primitive.SlotOffsets.Num() != SlotSet.TracedSlots.Num() + 2)
			{
				continue;
			}

			uint32 NumExpected = Primitive.SlotOffsets.Last() - Primitive.SlotOffsets[SlotSet.TracedSlots.Num()];
			for (int32 Slot = 0; Slot < SlotSet.TracedSlots.Num(); ++Slot)
			{
				NumExpected += SlotSet.TracedSlots[Slot].Geometry ? 0u : Primitive.SlotOffsets[Slot + 1] - Primitive.SlotOffsets[Slot];
			}

			if (uint32(Primitive.StaticPoseInstanceIndices.Num()) != NumExpected)
			{
				AddError(FString::Printf(TEXT("primitive %d has %d fallback instances, expected %u"), PrimitiveIndex, Primitive.StaticPoseInstanceIndices.Num(), NumExpected));
			}
		}
	}

	for (const FRemovedLODTable& Removed : RemovedLODTables)
	{
		const FRayTracingLODTable& LODTable = *Removed.LODTable;

		if (LODTable.SlotTable.GetNumSlots() != 0 || LODTable.Geometries.Num() != LODTable.SlotTable.GetRetiredPairs().Num())
		{
			Errors.Add(FString::Printf(TEXT("removed LOD table has %u slots, %d BLASes and %d retired pairs"), LODTable.SlotTable.GetNumSlots(), LODTable.Geometries.Num(), LODTable.SlotTable.GetRetiredPairs().Num()));
		}

		for (const FSkinningCacheSlotTable::FRetiredPair& Pair : LODTable.SlotTable.GetRetiredPairs())
		{
			UsedBytes += Pair.Block.Size;
		}

		GeometryBytes += LODTable.Geometries.GetBytes();
	}

	if (UsedBytes != VertexPages.GetAllocator().GetUsedBytes())
	{
		Errors.Add(FString::Printf(TEXT("slot and retired blocks use %llu bytes, allocator reports %llu"), UsedBytes, VertexPages.GetAllocator().GetUsedBytes()));
	}

	if (NumBuiltSlots != TotalBuiltSlots || NumSlots != TotalSlots || GeometryBytes != TotalGeometryBytes)
	{
		Errors.Add(FString::Printf(TEXT("totals: built %llu/%llu, slots %llu/%llu, geometry bytes %llu/%llu"),
			NumBuiltSlots, TotalBuiltSlots, NumSlots, TotalSlots, GeometryBytes, TotalGeometryBytes));
	}

	constexpr int32 MaxLoggedErrors = 16;

	for (int32 Index = 0; Index < FMath::Min(Errors.Num(), MaxLoggedErrors); ++Index)
	{
		UE_LOGF(LogRenderer, Error, "SkinningCache audit: %ls", *Errors[Index]);
	}

	if (Errors.Num() > MaxLoggedErrors)
	{
		UE_LOGF(LogRenderer, Error, "SkinningCache audit: %d more errors (%d total).", Errors.Num() - MaxLoggedErrors, Errors.Num());
	}
}

#endif // !UE_BUILD_SHIPPING

#endif // RHI_RAYTRACING
