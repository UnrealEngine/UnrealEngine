// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCache.h"

#include "Algo/Sort.h"

#if RHI_RAYTRACING
#include "Algo/AnyOf.h"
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

namespace UE::SkinningCache
{
	void SelectRayTracingInitialBuilds(TConstArrayView<FSkinningCacheRayTracingEntrySlots> EntrySlots, int32 Cursor, uint64 TriangleCap, FSkinningCacheRayTracingInitialBuilds& Out)
	{
		Out.Slots.Reset();
		uint64 NumTriangles = 0;
		Out.NextCursor = (Cursor >= 0 && Cursor < EntrySlots.Num()) ? Cursor : 0;

		const uint64 Cap = TriangleCap > 0 ? TriangleCap : MAX_uint64;
		const int32 FirstEntry = Out.NextCursor;
		int32 LastServedEntry = INDEX_NONE;
		bool bCapReached = false;

		for (int32 Visited = 0; Visited < EntrySlots.Num() && !bCapReached; ++Visited)
		{
			const int32 EntryIndex = (FirstEntry + Visited) % EntrySlots.Num();
			const FSkinningCacheRayTracingEntrySlots& Entry = EntrySlots[EntryIndex];

			if (!Entry.ActiveBits)
			{
				continue;
			}

			// Bits past the slot count are zero.
			const uint64 NumTrianglesPerSlot = FMath::Max(Entry.NumTrianglesPerSlot, 1u);
			const int32 NumWords = FBitSet::CalculateNumWords(Entry.ActiveBits->Num());

			for (int32 WordIndex = 0; WordIndex < NumWords && !bCapReached; ++WordIndex)
			{
				uint32 Unbuilt = Entry.ActiveBits->GetData()[WordIndex] & ~Entry.BuiltBits->GetData()[WordIndex];

				while (Unbuilt != 0)
				{
					// The first slot always fits.
					if (!Out.Slots.IsEmpty() && NumTriangles + NumTrianglesPerSlot > Cap)
					{
						bCapReached = true;
						break;
					}

					Out.Slots.Add({ EntryIndex, uint32(WordIndex) * NumBitsPerDWORD + FMath::CountTrailingZeros(Unbuilt) });
					NumTriangles += NumTrianglesPerSlot;
					Unbuilt &= Unbuilt - 1;
					LastServedEntry = EntryIndex;
				}
			}
		}

		if (bCapReached)
		{
			Out.NextCursor = (LastServedEntry + 1) % EntrySlots.Num();
		}
	}

	int32 SelectRayTracingRefitCandidates(TConstArrayView<FSkinningCacheRayTracingEntrySlots> EntrySlots, TFunctionRef<bool(const FSkinningCacheSlotRef&)> IsUpdatedThisFrame, FSkinningCacheSlotRefArray& Out)
	{
		Out.Reset();
		int32 NumUpdated = 0;

		for (int32 EntryIndex = 0; EntryIndex < EntrySlots.Num(); ++EntryIndex)
		{
			const FSkinningCacheRayTracingEntrySlots& Entry = EntrySlots[EntryIndex];

			if (!Entry.BuiltBits || !Entry.bGatheredThisFrame)
			{
				continue;
			}

			for (TConstSetBitIterator<> It(*Entry.BuiltBits); It; ++It)
			{
				const FSkinningCacheSlotRef Ref{ EntryIndex, uint32(It.GetIndex()) };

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

	void MakeSkinDispatches(TConstArrayView<FSkinningCacheSlotRef> Builds, TConstArrayView<FSkinningCacheSlotRef> GrantedRefits, TFunctionRef<int32(const FSkinningCacheSlotRef&)> GetPageIndex, FSkinningCacheSlotRefArray& OutSlots, TArray<FSkinningCacheSkinDispatch, SceneRenderingAllocator>& OutDispatches)
	{
		struct FKeyedSlot
		{
			FSkinningCacheSlotRef Ref;
			int32 PageIndex;
		};

		TArray<FKeyedSlot, SceneRenderingAllocator> Keyed;
		Keyed.Reserve(Builds.Num() + GrantedRefits.Num());

		for (TConstArrayView<FSkinningCacheSlotRef> Slots : { Builds, GrantedRefits })
		{
			for (const FSkinningCacheSlotRef& Ref : Slots)
			{
				Keyed.Add({ Ref, GetPageIndex(Ref) });
			}
		}

		Algo::Sort(Keyed, [](const FKeyedSlot& A, const FKeyedSlot& B)
		{
			if (A.Ref.EntryIndex != B.Ref.EntryIndex)
			{
				return A.Ref.EntryIndex < B.Ref.EntryIndex;
			}
			return A.PageIndex != B.PageIndex ? A.PageIndex < B.PageIndex : A.Ref.Slot < B.Ref.Slot;
		});

		OutSlots.Reset(Keyed.Num());
		OutDispatches.Reset();

		for (const FKeyedSlot& Slot : Keyed)
		{
			if (OutDispatches.IsEmpty() || OutDispatches.Last().EntryIndex != Slot.Ref.EntryIndex || OutDispatches.Last().PageIndex != Slot.PageIndex)
			{
				OutDispatches.Add({ Slot.Ref.EntryIndex, Slot.PageIndex, OutSlots.Num(), 0 });
			}

			OutSlots.Add(Slot.Ref);
			++OutDispatches.Last().NumSlots;
		}
	}
}

#if RHI_RAYTRACING

DECLARE_GPU_STAT(SkinningCache);

DECLARE_STATS_GROUP(TEXT("SkinningCache"), STATGROUP_SkinningCache, STATCAT_Advanced);
DECLARE_MEMORY_STAT(TEXT("Ray Tracing Page Memory"), STAT_SkinningCache_PageMemory, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("BLAS Memory"), STAT_SkinningCache_BLASMemory, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Active Slots"), STAT_SkinningCache_ActiveSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Built Slots"), STAT_SkinningCache_BuiltSlots, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Initial Build Triangles"), STAT_SkinningCache_InitialBuildTriangles, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Refit Candidates"), STAT_SkinningCache_RefitCandidates, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Refits Granted"), STAT_SkinningCache_RefitsGranted, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Refits Skipped"), STAT_SkinningCache_RefitsSkipped, STATGROUP_SkinningCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Duplicate Updates Skipped"), STAT_SkinningCache_DuplicateUpdatesSkipped, STATGROUP_SkinningCache);

CSV_DEFINE_CATEGORY(SkinningCache, true);

static int32 GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame = 250000;
static FAutoConsoleVariableRef CVarSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame(
	TEXT("r.Skinning.Cache.RayTracing.MaxInitialBuildTrianglesPerFrame"),
	GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame,
	TEXT("Maximum number of triangles of newly active instanced skinned mesh ray tracing cache slots skinned and built per frame, so mass\n")
	TEXT("activations spread over frames (slots waiting for their first build use static ray tracing geometry). Entries are served round-robin;\n")
	TEXT("at least one slot is built per frame while any is waiting. Refits share the dynamic geometry budget instead. 0 = unlimited."),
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

namespace UE::SkinningCache::Private
{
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

	/** BLASes addressed by the payload index stored with each block. A BLAS is created over one block and never rebound. */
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

		/** Returns the new BLAS's index, or INDEX_NONE if it could not be created. */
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

		/** Returns the released BLAS's bytes. */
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
}

struct FSkinningCacheRayTracingEntryTable
{
	using FSkinnedRayTracingGeometry = UE::SkinningCache::Private::FSkinnedRayTracingGeometry;

	explicit FSkinningCacheRayTracingEntryTable(uint32 BlockSize)
		: SlotTable(BlockSize)
	{
	}

	// Primitives sharing the entry. Never empty; the first one provides the skinning header.
	TArray<int32, TInlineAllocator<1>> Primitives;
	TOptional<FSkinningAssetBatchKey> BatchKey;

	int32 LODIndex = INDEX_NONE;
	uint32 NumVertices = 0;
	uint32 NumTrianglesPerSlot = 0;
	bool bReportsActiveSlots = false;

	FShaderResourceViewRHIRef SourcePositions;
	FShaderResourceViewRHIRef SourceTangents;
	FShaderResourceViewRHIRef WeightLookup;
	FShaderResourceViewRHIRef Weights;
	uint32 WeightStride = 0;
	uint32 MaxInfluences = 0;
	uint32 WeightIndexSize = 0;
	uint32 WeightSize = 0;
	bool bVariableInfluences = false;

	TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters> UniformBuffer;

	// Segments without vertex buffers; each BLAS points them at its block once, at creation.
	FRayTracingGeometryInitializer GeometryTemplate;

	// Blocks and their BLAS payloads (indices into Geometries), active and retired.
	FSkinningCacheSlotTable SlotTable;
	UE::SkinningCache::Private::FRayTracingGeometryPool Geometries;

	// Exposed (ExposedSlots) = built or pending.
	TBitArray<> BuiltBits;
	TArray<FSkinningRayTracingSlot> ExposedSlots;

	// Buffers of the pages holding the active slots' blocks, for the view.
	TArray<FRDGPooledBuffer*> PageBuffers;
};

FSkinningCache::FSkinningCache()
	: RayTracingStorage(
		TEXT("SkinningCache.RayTracingPage"),
		uint32(FMath::Clamp(GSkinningCacheRayTracingPageSizeMB, 1, 512)) * 1024u * 1024u,
		uint32(FMath::Max(GSkinningCacheRayTracingPageIdleFrames, 0)))
{
}

FSkinningCache::~FSkinningCache() = default;

void FSkinningCache::UpdatePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots)
{
	if (const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex))
	{
		const FSkinningCacheRayTracingEntryTable& Entry = *Entries[Primitive->EntryIndex];
		const bool bSameBatch = BatchKey ? (Entry.BatchKey.IsSet() && Entry.BatchKey.GetValue() == *BatchKey) : !Entry.BatchKey.IsSet();

		if (NumSlots > 0 && Primitive->MeshObject == MeshObject && bSameBatch && Entry.bReportsActiveSlots == bReportsActiveSlots)
		{
			// Capacity only: existing slots keep their blocks, BLASes and built state.
			if (Entry.SlotTable.GetNumSlots() != NumSlots)
			{
				ResizeEntry(Primitive->EntryIndex, NumSlots);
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
		FPendingPrimitive& Pending = PendingPrimitives.Add(PrimitiveIndex, { MeshObject, NumSlots });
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

	FPrimitive Primitive;

	if (Primitives.RemoveAndCopyValue(PrimitiveIndex, Primitive))
	{
		FSkinningCacheRayTracingEntryTable& Entry = *Entries[Primitive.EntryIndex];
		Entry.Primitives.RemoveSingleSwap(PrimitiveIndex);

		if (Entry.Primitives.IsEmpty())
		{
			RemoveEntry(Primitive.EntryIndex);
		}
	}
}

void FSkinningCache::AddPrimitiveRecord(int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, int32 EntryIndex)
{
	Primitives.Add(PrimitiveIndex, { &MeshObject, EntryIndex });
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
	if (const int32* BatchEntryIndex = BatchKey ? BatchEntries.Find(*BatchKey) : nullptr)
	{
		FSkinningCacheRayTracingEntryTable& Entry = *Entries[*BatchEntryIndex];

		if (Entry.bReportsActiveSlots == bReportsActiveSlots)
		{
			Entry.Primitives.Add(PrimitiveIndex);
			AddPrimitiveRecord(PrimitiveIndex, MeshObject, *BatchEntryIndex);

			if (Entry.SlotTable.GetNumSlots() != NumSlots)
			{
				ResizeEntry(*BatchEntryIndex, NumSlots);
			}
			return ECreateResult::Created;
		}
	}

	ECreateResult Result = ECreateResult::Unsupported;
	TUniquePtr<FSkinningCacheRayTracingEntryTable> NewEntry = CreateEntry(RHICmdList, MeshObject, Result);

	if (!NewEntry)
	{
		return Result;
	}

	NewEntry->Primitives.Add(PrimitiveIndex);
	NewEntry->bReportsActiveSlots = bReportsActiveSlots;

	if (BatchKey)
	{
		NewEntry->BatchKey = *BatchKey;
	}

	const int32 EntryIndex = Entries.Add(MoveTemp(NewEntry));
	AddPrimitiveRecord(PrimitiveIndex, MeshObject, EntryIndex);

	if (BatchKey)
	{
		BatchEntries.Add(*BatchKey, EntryIndex);
	}

	ResizeEntry(EntryIndex, NumSlots);

	return ECreateResult::Created;
}

void FSkinningCache::RemoveEntry(int32 EntryIndex)
{
	using namespace UE::SkinningCache::Private;

	FSkinningCacheRayTracingEntryTable& Entry = *Entries[EntryIndex];
	const uint32 FrameNumber = GFrameNumberRenderThread;

	// Retire every slot; the entry has no primitives left, so nothing is regrouped.
	Entry.SlotTable.SetNumSlots(0, FrameNumber, [this, &Entry](uint32 Slot)
	{
		TotalBuiltSlots -= Entry.BuiltBits[Slot] ? 1 : 0;
	});

	TotalSlots -= Entry.ExposedSlots.Num();
	PendingSlotChangeEntries.Remove(EntryIndex);
	PendingBuilds.RemoveSlots(EntryIndex, 0);

	if (Entry.BatchKey.IsSet())
	{
		const int32* BatchEntryIndex = BatchEntries.Find(Entry.BatchKey.GetValue());

		if (BatchEntryIndex && *BatchEntryIndex == EntryIndex)
		{
			BatchEntries.Remove(Entry.BatchKey.GetValue());
		}
	}

	// Keep the BLASes and blocks until the frame advances; views or passes added this frame may reference them.
	RemovedEntries.Add({ MoveTemp(Entries[EntryIndex]), FrameNumber });
	Entries.RemoveAt(EntryIndex);
}

void FSkinningCache::ReleaseRemovedEntries(uint32 FrameNumber)
{
	for (int32 Index = RemovedEntries.Num() - 1; Index >= 0; --Index)
	{
		FRemovedEntry& Removed = RemovedEntries[Index];

		if (Removed.RemovedFrame == FrameNumber)
		{
			continue;
		}

		FSkinningCacheRayTracingEntryTable& Entry = *Removed.Entry;
		Entry.SlotTable.ReleaseRetired(RayTracingStorage, FrameNumber, 0, true, [this, &Entry](int32 Payload)
		{
			TotalGeometryBytes -= Entry.Geometries.Release(Payload);
		});

		RemovedEntries.RemoveAtSwap(Index, EAllowShrinking::No);
	}
}

void FSkinningCache::ResizeEntry(int32 EntryIndex, uint32 NumSlots)
{
	using namespace UE::SkinningCache::Private;

	FSkinningCacheRayTracingEntryTable& Entry = *Entries[EntryIndex];
	const uint32 OldNumSlots = Entry.SlotTable.GetNumSlots();
	bool bBuiltSlotsChanged = false;

	Entry.SlotTable.SetNumSlots(NumSlots, GFrameNumberRenderThread, [this, &Entry, &bBuiltSlotsChanged](uint32 Slot)
	{
		bBuiltSlotsChanged |= Entry.ExposedSlots[Slot].Geometry != nullptr;
		ResetSlot(Entry, Slot);
	});

	Entry.BuiltBits.SetNum(int32(NumSlots), false);
	Entry.ExposedSlots.SetNum(NumSlots);
	PendingBuilds.RemoveSlots(EntryIndex, NumSlots);
	TotalSlots = TotalSlots - OldNumSlots + NumSlots;

	Entry.PageBuffers.Reset();
	for (const FSkinningCacheSlotTable::FPageUse& PageUse : Entry.SlotTable.GetPageUses())
	{
		Entry.PageBuffers.Add(RayTracingStorage.GetPooledBuffer(PageUse.PageIndex));
	}

	if (!Entry.bReportsActiveSlots)
	{
		Entry.SlotTable.SetAllRequested();
	}

	if (Entry.SlotTable.HasPendingSlotChanges())
	{
		PendingSlotChangeEntries.Add(EntryIndex);
	}

	// Grouping depends on the slot count; regrouping also refreshes the fallback instances.
	for (int32 PrimitiveIndex : Entry.Primitives)
	{
		DirtyInstancePrimitives.Add(PrimitiveIndex);
	}

	if (bBuiltSlotsChanged)
	{
		MarkExposureChanged(Entry);
	}
}

void FSkinningCache::SetRequestedActiveSlots(int32 PrimitiveIndex, const FSkinningActiveSlotBits& Requested)
{
	const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex);

	if (!Primitive)
	{
		return;
	}

	FSkinningCacheRayTracingEntryTable& Entry = *Entries[Primitive->EntryIndex];

	if (Entry.bReportsActiveSlots)
	{
		Entry.SlotTable.SetRequested(Requested);

		if (Entry.SlotTable.HasPendingSlotChanges())
		{
			PendingSlotChangeEntries.Add(Primitive->EntryIndex);
		}
	}
}

void FSkinningCache::ApplyRequestedSlots(FRHICommandListBase& RHICmdList, int32 EntryIndex)
{
	using namespace UE::SkinningCache::Private;

	FSkinningCacheRayTracingEntryTable& Entry = *Entries[EntryIndex];
	bool bBuiltSlotsChanged = false;
	int32 NumActivated = 0;
	int32 NumDeactivated = 0;

	const auto CreateGeometry = [this, &RHICmdList, &Entry](uint32 Slot, const FSkinningCacheBlock& Block) -> int32
	{
		const uint64 BytesBefore = Entry.Geometries.GetBytes();
		const int32 Payload = Entry.Geometries.Create(RHICmdList, Entry.GeometryTemplate, RayTracingStorage.GetBuffer(Block.PageIndex), Block.Offset, Entry.LODIndex, Slot);
		TotalGeometryBytes += Entry.Geometries.GetBytes() - BytesBefore;
		return Payload;
	};

	Entry.SlotTable.ApplyRequested(RHICmdList, RayTracingStorage, GFrameNumberRenderThread, CreateGeometry,
		[&NumActivated](uint32 Slot, bool bReusedPayload)
		{
			// Activated slots start unbuilt: a reused BLAS still holds its previous slot's vertices.
			++NumActivated;
		},
		[this, &Entry, &bBuiltSlotsChanged, &NumDeactivated](uint32 Slot)
		{
			++NumDeactivated;
			bBuiltSlotsChanged |= Entry.ExposedSlots[Slot].Geometry != nullptr;
			ResetSlot(Entry, Slot);
		});

	if (NumActivated > 0 || NumDeactivated > 0)
	{
		Entry.PageBuffers.Reset();
		for (const FSkinningCacheSlotTable::FPageUse& PageUse : Entry.SlotTable.GetPageUses())
		{
			Entry.PageBuffers.Add(RayTracingStorage.GetPooledBuffer(PageUse.PageIndex));
		}
	}

	if (Entry.SlotTable.HasPendingSlotChanges() && !bReportedAllocationFailure)
	{
		bReportedAllocationFailure = true;
		UE_LOGF(LogRenderer, Warning, "Skinning cache: failed to allocate %u bytes of vertex storage or a BLAS; affected slots use static ray tracing geometry and are retried with a backoff of up to %u frames.", Entry.SlotTable.GetBlockSize(), FSkinningCacheSlotTable::MaxActivationBackoff);
	}

	if (bBuiltSlotsChanged)
	{
		MarkExposureChanged(Entry);
	}
}

void FSkinningCache::ResetSlot(FSkinningCacheRayTracingEntryTable& Entry, uint32 Slot)
{
	// Pending slots are exposed before they are built.
	Entry.ExposedSlots[Slot].Geometry = nullptr;

	if (Entry.BuiltBits[Slot])
	{
		Entry.BuiltBits[Slot] = false;
		--TotalBuiltSlots;
	}
}

void FSkinningCache::MarkExposureChanged(FSkinningCacheRayTracingEntryTable& Entry)
{
	for (int32 PrimitiveIndex : Entry.Primitives)
	{
		DirtyFallbackPrimitives.Add(PrimitiveIndex);
	}
}

void FSkinningCache::MarkInstancesDirty(int32 PrimitiveIndex)
{
	if (Primitives.Contains(PrimitiveIndex))
	{
		DirtyInstancePrimitives.Add(PrimitiveIndex);
	}
}

void FSkinningCache::UpdateInstanceGroups(TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData)
{
	for (int32 PrimitiveIndex : DirtyInstancePrimitives)
	{
		FPrimitive& Primitive = Primitives.FindChecked(PrimitiveIndex);
		const FInstanceSceneDataBuffers* InstanceData = GetInstanceData(PrimitiveIndex);
		const int32 NumInstances = InstanceData ? InstanceData->GetNumInstances() : 0;
		const TArray<uint32>* SkinningData = InstanceData ? &InstanceData->GetReadView().InstanceSkinningData : nullptr;
		const uint32 NumSlots = Entries[Primitive.EntryIndex]->SlotTable.GetNumSlots();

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
	const FSkinningCacheRayTracingEntryTable& Entry = *Entries[Primitive.EntryIndex];
	const int32 NumSlots = Entry.ExposedSlots.Num();
	Primitive.FallbackInstanceIndices.Reset();

	if (Primitive.SlotOffsets.Num() != NumSlots + 2)
	{
		return;
	}

	for (int32 Slot = 0; Slot <= NumSlots; ++Slot)
	{
		const uint32 First = Primitive.SlotOffsets[Slot];
		const uint32 End = Primitive.SlotOffsets[Slot + 1];

		// The last group holds out of range slots, which never have geometry.
		if (First != End && (Slot == NumSlots || !Entry.ExposedSlots[Slot].Geometry))
		{
			Primitive.FallbackInstanceIndices.Append(MakeArrayView(Primitive.InstanceIndices).Slice(First, End - First));
		}
	}
}

void FSkinningCache::UpdateForScene(FRHICommandListBase& RHICmdList)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCache::Private;

	const uint32 FrameNumber = GFrameNumberRenderThread;

	// Active slot changes, including retries of earlier allocation failures.
	for (auto It = PendingSlotChangeEntries.CreateIterator(); It; ++It)
	{
		ApplyRequestedSlots(RHICmdList, *It);

		if (!Entries[*It]->SlotTable.HasPendingSlotChanges())
		{
			It.RemoveCurrent();
		}
	}

	if (LastReleaseFrame != FrameNumber)
	{
		LastReleaseFrame = FrameNumber;
		ReleaseRemovedEntries(FrameNumber);
		const uint32 IdleFrames = uint32(FMath::Max(GSkinningCacheRayTracingPageIdleFrames, 0));

		for (TUniquePtr<FSkinningCacheRayTracingEntryTable>& EntryPtr : Entries)
		{
			FSkinningCacheRayTracingEntryTable& Entry = *EntryPtr;
			Entry.SlotTable.ReleaseRetired(RayTracingStorage, FrameNumber, IdleFrames, false, [this, &Entry](int32 Payload)
			{
				TotalGeometryBytes -= Entry.Geometries.Release(Payload);
			});
		}

		// After the pairs, whose blocks keep their pages in use.
		RayTracingStorage.Tick();
	}

	UpdatePendingBuilds();

	for (int32 PrimitiveIndex : DirtyFallbackPrimitives)
	{
		UpdateFallbackInstances(Primitives.FindChecked(PrimitiveIndex));
	}
	DirtyFallbackPrimitives.Reset();

	uint64 TotalActiveSlots = 0;
	for (const TUniquePtr<FSkinningCacheRayTracingEntryTable>& Entry : Entries)
	{
		TotalActiveSlots += Entry->SlotTable.GetNumActiveSlots();
	}

	const uint64 PageBytes = RayTracingStorage.GetAllocator().GetPageBytes();
	SET_MEMORY_STAT(STAT_SkinningCache_PageMemory, PageBytes);
	SET_MEMORY_STAT(STAT_SkinningCache_BLASMemory, TotalGeometryBytes);
	SET_DWORD_STAT(STAT_SkinningCache_ActiveSlots, uint32(TotalActiveSlots));
	SET_DWORD_STAT(STAT_SkinningCache_BuiltSlots, uint32(TotalBuiltSlots));

#if !UE_BUILD_SHIPPING
	if (GSkinningCacheAudit)
	{
		Audit();
	}
#endif
}

void FSkinningCache::GetEntrySlots(bool bWithGatherState, TArray<FSkinningCacheRayTracingEntrySlots, SceneRenderingAllocator>& OutEntrySlots) const
{
	// LastUpdatedFrame's clock.
	const uint32 FrameNumber = uint32(GFrameCounterRenderThread);
	OutEntrySlots.SetNum(Entries.GetMaxIndex());

	for (TSparseArray<TUniquePtr<FSkinningCacheRayTracingEntryTable>>::TConstIterator It(Entries); It; ++It)
	{
		const FSkinningCacheRayTracingEntryTable& Entry = **It;
		FSkinningCacheRayTracingEntrySlots& Slots = OutEntrySlots[It.GetIndex()];
		Slots.ActiveBits = &Entry.SlotTable.GetActiveBits();
		Slots.BuiltBits = &Entry.BuiltBits;
		Slots.NumTrianglesPerSlot = Entry.NumTrianglesPerSlot;

		Slots.bGatheredThisFrame = bWithGatherState && Algo::AnyOf(Entry.Primitives, [this, FrameNumber](int32 PrimitiveIndex)
		{
			return LastGatheredFrames[PrimitiveIndex] == FrameNumber;
		});
	}
}

void FSkinningCache::UpdatePendingBuilds()
{
	using namespace UE::SkinningCache;

	// Unbuilt: RemoveSlots dropped slots that went away.
	for (const FSkinningCacheSlotRef& Ref : PendingBuilds.GetSlots())
	{
		FSkinningCacheRayTracingEntryTable& Entry = *Entries[Ref.EntryIndex];
		checkSlow(!Entry.BuiltBits[Ref.Slot]);
		Entry.ExposedSlots[Ref.Slot].Geometry = nullptr;
		MarkExposureChanged(Entry);
	}

	TArray<FSkinningCacheRayTracingEntrySlots, SceneRenderingAllocator> EntrySlots;
	GetEntrySlots(false, EntrySlots);
	PendingBuilds.Select(EntrySlots, uint64(FMath::Max(GSkinningCacheRayTracingMaxInitialBuildTrianglesPerFrame, 0)), GFrameCounterRenderThread);

	// The render's update pass builds them before its TLAS.
	for (const FSkinningCacheSlotRef& Ref : PendingBuilds.GetSlots())
	{
		FSkinningCacheRayTracingEntryTable& Entry = *Entries[Ref.EntryIndex];
		Entry.ExposedSlots[Ref.Slot].Geometry = &Entry.Geometries.Get(Entry.SlotTable.GetSlot(Ref.Slot).Payload);
		MarkExposureChanged(Entry);
	}
}

void FSkinningCache::GetRequests(TArray<FRayTracingExternalUpdateRequest>& OutBuilds, TArray<FRayTracingExternalUpdateRequest>& OutRefits)
{
	using namespace UE::SkinningCache;

	NumRefitRequests = 0;

	if (Entries.IsEmpty())
	{
		return;
	}

	TArray<FSkinningCacheRayTracingEntrySlots, SceneRenderingAllocator> EntrySlots;
	GetEntrySlots(true, EntrySlots);

	// Earlier renders of the frame already updated these.
	FSkinningCacheSlotRefArray Refits;
	const int32 NumDuplicates = SelectRayTracingRefitCandidates(EntrySlots, [this](const FSkinningCacheSlotRef& Ref)
	{
		const FSkinningCacheRayTracingEntryTable& Entry = *Entries[Ref.EntryIndex];
		return Entry.Geometries.Get(Entry.SlotTable.GetSlot(Ref.Slot).Payload).LastUpdatedFrame == GFrameCounterRenderThread;
	}, Refits);

	const auto AddRequests = [this](TConstArrayView<FSkinningCacheSlotRef> Slots, TArray<FRayTracingExternalUpdateRequest>& OutRequests)
	{
		OutRequests.Reserve(OutRequests.Num() + Slots.Num());

		for (const FSkinningCacheSlotRef& Ref : Slots)
		{
			FSkinningCacheRayTracingEntryTable& Entry = *Entries[Ref.EntryIndex];

			// A slot shared across the scene has no view distance.
			FRayTracingExternalUpdateRequest& Request = OutRequests.AddDefaulted_GetRef();
			Request.Geometry = &Entry.Geometries.Get(Entry.SlotTable.GetSlot(Ref.Slot).Payload);
			Request.Priority = 0.5f;
			Request.UserData = PackSlotRef(Ref);
		}
	};

	AddRequests(PendingBuilds.GetSlots(), OutBuilds);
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

	const TConstArrayView<FSkinningCacheSlotRef> Builds = PendingBuilds.GetSlots();
	checkf(BuildRequests.Num() == Builds.Num(), TEXT("The dynamic geometry manager builds every requested initial build."));

	FSkinningCacheSlotRefArray Refits;
	Refits.Reserve(GrantedRefitRequests.Num());

	for (const FRayTracingExternalUpdateRequest& Request : GrantedRefitRequests)
	{
		Refits.Add(UnpackSlotRef(Request.UserData));
	}

	// Skipped refits write nothing, so their BLAS stays consistent.
	if (!Builds.IsEmpty() || !Refits.IsEmpty())
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningCache, "SkinningCache");

		FSkinningCacheSlotRefArray Slots;
		TArray<FSkinningCacheSkinDispatch, SceneRenderingAllocator> SkinDispatches;
		MakeSkinDispatches(Builds, Refits, [this](const FSkinningCacheSlotRef& Ref)
		{
			const FSkinningCacheRayTracingEntryTable& Entry = *Entries[Ref.EntryIndex];
			return Entry.SlotTable.GetSlot(Ref.Slot).Block.PageIndex;
		}, Slots, SkinDispatches);

		TArray<FBoundSkinDispatch, FRDGArrayAllocator>& Dispatches = *GraphBuilder.AllocObject<TArray<FBoundSkinDispatch, FRDGArrayAllocator>>();
		TArray<uint32, FRDGArrayAllocator>& SlotList = *GraphBuilder.AllocObject<TArray<uint32, FRDGArrayAllocator>>();
		TMap<int32, FRDGBufferRef, TInlineSetAllocator<8>> RegisteredPages;
		FSkinningCacheSkinPassParameters* SkinPassParameters = GraphBuilder.AllocParameters<FSkinningCacheSkinPassParameters>();

		Dispatches.Reserve(SkinDispatches.Num());
		SlotList.Reserve(Slots.Num() * 2);

		for (const FSkinningCacheSkinDispatch& SkinDispatch : SkinDispatches)
		{
			const FSkinningCacheRayTracingEntryTable& Entry = *Entries[SkinDispatch.EntryIndex];
			FRDGBufferRef& PageBuffer = RegisteredPages.FindOrAdd(SkinDispatch.PageIndex);

			if (!PageBuffer)
			{
				PageBuffer = GraphBuilder.RegisterExternalBuffer(RayTracingStorage.GetPooledBuffer(SkinDispatch.PageIndex));
				SkinPassParameters->Outputs.Emplace(PageBuffer, ERHIAccess::UAVCompute);
				OutBuildInputs.Add(PageBuffer);
			}

			// The entry's primitive list can change before the pass executes, so capture the header owner now.
			Dispatches.Add({ &Entry, RayTracingStorage.GetUAV(SkinDispatch.PageIndex), uint32(Entry.Primitives[0]), uint32(SkinDispatch.FirstSlot), uint32(SkinDispatch.NumSlots) });

			for (const FSkinningCacheSlotRef& Ref : MakeArrayView(Slots).Slice(SkinDispatch.FirstSlot, SkinDispatch.NumSlots))
			{
				SlotList.Add(Ref.Slot);
				SlotList.Add(Entry.SlotTable.GetSlot(Ref.Slot).Block.Offset / sizeof(uint32));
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
				const FSkinningCacheRayTracingEntryTable& Entry = *Dispatch.Entry;
				Parameters.SourcePositions = Entry.SourcePositions;
				Parameters.SourceTangents = Entry.SourceTangents;
				Parameters.Weights = Entry.Weights;
				Parameters.WeightLookup = Entry.WeightLookup;
				Parameters.OutVertices = Dispatch.OutputUAV;
				Parameters.PrimitiveIndex = Dispatch.PrimitiveIndex;
				Parameters.NumVertices = Entry.NumVertices;
				Parameters.WeightStride = Entry.WeightStride;
				Parameters.MaxInfluences = Entry.MaxInfluences;
				Parameters.WeightIndexSize = Entry.WeightIndexSize;
				Parameters.WeightSize = Entry.WeightSize;
				Parameters.bVariableInfluences = Entry.bVariableInfluences ? 1u : 0u;

				const uint32 NumVertexGroups = FMath::DivideAndRoundUp(Entry.NumVertices, FSkinningCacheSkinCS::ThreadGroupSize);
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
	for (const FSkinningCacheSlotRef& Ref : Builds)
	{
		FSkinningCacheRayTracingEntryTable& Entry = *Entries[Ref.EntryIndex];
		NumInitialBuildTriangles += Entry.NumTrianglesPerSlot;
		check(Entry.ExposedSlots[Ref.Slot].Geometry == &Entry.Geometries.Get(Entry.SlotTable.GetSlot(Ref.Slot).Payload));
		Entry.BuiltBits[Ref.Slot] = true;
		++TotalBuiltSlots;
	}

	PendingBuilds.Commit(GFrameCounterRenderThread);

	const int32 NumSkipped = int32(NumRefitRequests) - Refits.Num();
	INC_DWORD_STAT_BY(STAT_SkinningCache_InitialBuildTriangles, NumInitialBuildTriangles);
	INC_DWORD_STAT_BY(STAT_SkinningCache_RefitsGranted, Refits.Num());
	INC_DWORD_STAT_BY(STAT_SkinningCache_RefitsSkipped, NumSkipped);
	CSV_CUSTOM_STAT(SkinningCache, InitialBuildTriangles, int32(NumInitialBuildTriangles), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, RefitsGranted, Refits.Num(), ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(SkinningCache, RefitsSkipped, NumSkipped, ECsvCustomStatOp::Accumulate);

}

FSkinningRayTracingView FSkinningCache::GetView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const
{
	const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex);

	if (!Primitive || Primitive->MeshObject != MeshObject)
	{
		return {};
	}

	const FSkinningCacheRayTracingEntryTable& Entry = *Entries[Primitive->EntryIndex];

	// Not grouped for the current slot count yet.
	if (Primitive->SlotOffsets.Num() != Entry.ExposedSlots.Num() + 2)
	{
		return {};
	}

	LastGatheredFrames[PrimitiveIndex] = uint32(GFrameCounterRenderThread);

	FSkinningRayTracingView View;
	View.Slots = Entry.ExposedSlots;
	View.InstanceIndices = Primitive->InstanceIndices;
	View.SlotOffsets = Primitive->SlotOffsets;
	View.FallbackInstanceIndices = Primitive->FallbackInstanceIndices;
	View.VertexBuffers = Entry.PageBuffers;
	View.VertexFactoryUniformBuffer = Entry.UniformBuffer.GetReference();
	View.LODIndex = Entry.LODIndex;
	return View;
}

TUniquePtr<FSkinningCacheRayTracingEntryTable> FSkinningCache::CreateEntry(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, ECreateResult& OutResult) const
{
	using namespace UE::SkinningCache::Private;

	OutResult = ECreateResult::Unsupported;

	const FSkeletalMeshRenderData& RenderData = MeshObject.GetSkeletalMeshRenderData();
	const int32 LODIndex = GetCoarsestLOD(RenderData);

	// Transforms are laid out by the unified bone map, which is the only layout valid for a LOD other than the rendered one.
	if (LODIndex == INDEX_NONE || !RenderData.HasUnifiedBoneMap())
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
	TUniquePtr<FSkinningCacheRayTracingEntryTable> Entry = MakeUnique<FSkinningCacheRayTracingEntryTable>(Align(NumVertices * uint32(sizeof(FSkinningCacheVertex)), FSkinningCacheBlockAllocator::Alignment));
	Entry->LODIndex = LODIndex;
	Entry->NumVertices = NumVertices;
	Entry->SourcePositions = SourcePositions;
	Entry->SourceTangents = SourceTangents;
	Entry->bVariableInfluences = bVariableInfluences;
	Entry->WeightStride = LODData.SkinWeightVertexBuffer.GetConstantInfluencesVertexStride();
	Entry->MaxInfluences = LODData.SkinWeightVertexBuffer.GetMaxBoneInfluences();
	Entry->WeightIndexSize = LODData.SkinWeightVertexBuffer.GetBoneIndexByteSize();
	Entry->WeightSize = LODData.SkinWeightVertexBuffer.GetBoneWeightByteSize();

	// A byte view lets one shader path decode both constant and variable influence layouts.
	Entry->Weights = RHICmdList.CreateShaderResourceView(
		WeightData->VertexBufferRHI,
		FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(PF_R8_UINT));

	Entry->WeightLookup = WeightLookup ? WeightLookup : Entry->Weights.GetReference();

	FRayTracingGeometryInitializer& Initializer = Entry->GeometryTemplate;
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

	Entry->NumTrianglesPerSlot = Initializer.TotalPrimitiveCount;

	FLocalVertexFactoryUniformShaderParameters UniformParameters;
	GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);
	UniformParameters.Flags |= static_cast<uint32>(ELocalVertexFactoryFlags::TangentsInHitGroupVertexBuffer);
	Entry->UniformBuffer = TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame);

	OutResult = ECreateResult::Created;
	return Entry;
}

#if !UE_BUILD_SHIPPING

void FSkinningCache::Audit() const
{
	using namespace UE::SkinningCache::Private;

	TArray<FString> Errors;
	RayTracingStorage.GetAllocator().Validate(Errors);

	// Exposed = built + pending initial builds, which must be active and unbuilt.
	TSet<uint64> PendingSlots;
	for (const FSkinningCacheSlotRef& Ref : PendingBuilds.GetSlots())
	{
		const FSkinningCacheRayTracingEntryTable* Entry = Entries.IsValidIndex(Ref.EntryIndex) ? Entries[Ref.EntryIndex].Get() : nullptr;

		if (!Entry || Ref.Slot >= Entry->SlotTable.GetNumSlots() || !Entry->SlotTable.IsActive(Ref.Slot) || Entry->BuiltBits[Ref.Slot])
		{
			Errors.Add(FString::Printf(TEXT("pending initial build (entry %d, slot %u) is not an active unbuilt slot"), Ref.EntryIndex, Ref.Slot));
		}

		bool bAlreadyPending = false;
		PendingSlots.Add((uint64(uint32(Ref.EntryIndex)) << 32) | Ref.Slot, &bAlreadyPending);

		if (bAlreadyPending)
		{
			Errors.Add(FString::Printf(TEXT("pending initial build (entry %d, slot %u) is listed twice"), Ref.EntryIndex, Ref.Slot));
		}
	}

	uint64 UsedBytes = 0;
	uint64 NumBuiltSlots = 0;
	uint64 NumSlots = 0;
	uint64 GeometryBytes = 0;

	for (TSparseArray<TUniquePtr<FSkinningCacheRayTracingEntryTable>>::TConstIterator It(Entries); It; ++It)
	{
		const FSkinningCacheRayTracingEntryTable& Entry = **It;
		const int32 EntryIndex = It.GetIndex();
		const FSkinningCacheSlotTable& SlotTable = Entry.SlotTable;
		const auto AddError = [&Errors, EntryIndex](const FString& Message)
		{
			Errors.Add(FString::Printf(TEXT("entry %d: %s"), EntryIndex, *Message));
		};

		TArray<FString> TableErrors;
		if (!SlotTable.Validate(TableErrors))
		{
			for (const FString& Error : TableErrors)
			{
				AddError(Error);
			}
		}

		if (Entry.ExposedSlots.Num() != int32(SlotTable.GetNumSlots()) || Entry.BuiltBits.Num() != int32(SlotTable.GetNumSlots()))
		{
			AddError(FString::Printf(TEXT("view slots %d / built bits %d for %u slots"), Entry.ExposedSlots.Num(), Entry.BuiltBits.Num(), SlotTable.GetNumSlots()));
			continue;
		}

		const auto CheckGeometry = [&](int32 Payload, const FSkinningCacheBlock& Block, const TCHAR* What)
		{
			if (!Entry.Geometries.IsValidIndex(Payload))
			{
				AddError(FString::Printf(TEXT("%s has no BLAS (payload %d)"), What, Payload));
				return;
			}

			for (const FRayTracingGeometrySegment& Segment : Entry.Geometries.Get(Payload).GetInitializer().Segments)
			{
				if (Segment.VertexBuffer != RayTracingStorage.GetBuffer(Block.PageIndex) || Segment.VertexBufferOffset != Block.Offset)
				{
					AddError(FString::Printf(TEXT("%s BLAS does not point at its block (page %d, offset %u vs %u)"), What, Block.PageIndex, Segment.VertexBufferOffset, Block.Offset));
					break;
				}
			}
		};

		for (uint32 Slot = 0; Slot < SlotTable.GetNumSlots(); ++Slot)
		{
			const bool bActive = SlotTable.IsActive(Slot);
			const bool bBuilt = Entry.BuiltBits[Slot];
			const FRayTracingGeometry* ViewGeometry = Entry.ExposedSlots[Slot].Geometry;

			if (bBuilt && !bActive)
			{
				AddError(FString::Printf(TEXT("slot %u is built but inactive"), Slot));
			}

			if (bActive)
			{
				const FSkinningCacheSlotTable::FSlot& SlotData = SlotTable.GetSlot(Slot);
				CheckGeometry(SlotData.Payload, SlotData.Block, *FString::Printf(TEXT("slot %u"), Slot));
				UsedBytes += SlotData.Block.Size;

				const bool bPending = PendingSlots.Contains((uint64(uint32(EntryIndex)) << 32) | Slot);
				const FRayTracingGeometry* Expected = (bBuilt || bPending) && Entry.Geometries.IsValidIndex(SlotData.Payload) ? &Entry.Geometries.Get(SlotData.Payload) : nullptr;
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

		if (Entry.Geometries.Num() != int32(SlotTable.GetNumActiveSlots()) + SlotTable.GetRetiredPairs().Num())
		{
			AddError(FString::Printf(TEXT("%d BLASes for %u active slots and %d retired pairs"), Entry.Geometries.Num(), SlotTable.GetNumActiveSlots(), SlotTable.GetRetiredPairs().Num()));
		}

		if (Entry.PageBuffers.Num() != SlotTable.GetPageUses().Num())
		{
			AddError(FString::Printf(TEXT("%d page buffers for %d pages in use"), Entry.PageBuffers.Num(), SlotTable.GetPageUses().Num()));
		}

		// Fallback instances: exactly those of unbuilt and out of range slots.
		for (int32 PrimitiveIndex : Entry.Primitives)
		{
			const FPrimitive& Primitive = Primitives.FindChecked(PrimitiveIndex);

			if (DirtyInstancePrimitives.Contains(PrimitiveIndex) || Primitive.SlotOffsets.Num() != Entry.ExposedSlots.Num() + 2)
			{
				continue;
			}

			uint32 NumExpected = Primitive.SlotOffsets.Last() - Primitive.SlotOffsets[Entry.ExposedSlots.Num()];
			for (int32 Slot = 0; Slot < Entry.ExposedSlots.Num(); ++Slot)
			{
				NumExpected += Entry.ExposedSlots[Slot].Geometry ? 0u : Primitive.SlotOffsets[Slot + 1] - Primitive.SlotOffsets[Slot];
			}

			if (uint32(Primitive.FallbackInstanceIndices.Num()) != NumExpected)
			{
				AddError(FString::Printf(TEXT("primitive %d has %d fallback instances, expected %u"), PrimitiveIndex, Primitive.FallbackInstanceIndices.Num(), NumExpected));
			}
		}

		NumSlots += SlotTable.GetNumSlots();
		GeometryBytes += Entry.Geometries.GetBytes();
	}

	for (const FRemovedEntry& Removed : RemovedEntries)
	{
		const FSkinningCacheRayTracingEntryTable& Entry = *Removed.Entry;

		if (Entry.SlotTable.GetNumSlots() != 0 || Entry.Geometries.Num() != Entry.SlotTable.GetRetiredPairs().Num())
		{
			Errors.Add(FString::Printf(TEXT("removed entry has %u slots, %d BLASes and %d retired pairs"), Entry.SlotTable.GetNumSlots(), Entry.Geometries.Num(), Entry.SlotTable.GetRetiredPairs().Num()));
		}

		for (const FSkinningCacheSlotTable::FRetiredPair& Pair : Entry.SlotTable.GetRetiredPairs())
		{
			UsedBytes += Pair.Block.Size;
		}

		GeometryBytes += Entry.Geometries.GetBytes();
	}

	if (UsedBytes != RayTracingStorage.GetAllocator().GetUsedBytes())
	{
		Errors.Add(FString::Printf(TEXT("slot and retired blocks use %llu bytes, allocator reports %llu"), UsedBytes, RayTracingStorage.GetAllocator().GetUsedBytes()));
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
