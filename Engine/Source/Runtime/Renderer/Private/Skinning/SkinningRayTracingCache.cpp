// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningRayTracingCache.h"

#if RHI_RAYTRACING
#include "Algo/AnyOf.h"
#include "Algo/Sort.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "InstanceDataSceneProxy.h"
#include "LocalVertexFactory.h"
#include "LogRenderer.h"
#include "RayTracingGeometry.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#endif

void FSkinningRayTracingScheduler::Schedule(TConstArrayView<FEntry> Entries, uint32 TriangleBudget, TArray<FWork>& OutWork)
{
	uint64 RemainingTriangles = TriangleBudget > 0 ? TriangleBudget : MAX_uint64;
	bool bScheduledAny = false;

	// Takes one slot if it fits the budget; the first slot of a call always fits.
	const auto TakeSlot = [&RemainingTriangles, &bScheduledAny](const FEntry& Entry)
	{
		const uint64 NumTriangles = FMath::Max(Entry.NumTrianglesPerSlot, 1u);

		if (bScheduledAny && NumTriangles > RemainingTriangles)
		{
			RemainingTriangles = 0;
			return false;
		}

		RemainingTriangles -= FMath::Min(RemainingTriangles, NumTriangles);
		bScheduledAny = true;
		return true;
	};

	if (BuildCursorEntry >= Entries.Num())
	{
		BuildCursorEntry = 0;
	}

	// Initial builds resume after the last entry served, so constant demand on one entry can't starve the others.
	int32 LastBuiltEntry = INDEX_NONE;

	for (int32 Visited = 0; Visited < Entries.Num() && RemainingTriangles > 0; ++Visited)
	{
		const int32 EntryIndex = (BuildCursorEntry + Visited) % Entries.Num();
		const FEntry& Entry = Entries[EntryIndex];

		if (!Entry.ActiveBits)
		{
			continue;
		}

		// Active and not built, a word at a time. Bits past the slot count are zero.
		const int32 NumWords = FBitSet::CalculateNumWords(Entry.ActiveBits->Num());

		for (int32 WordIndex = 0; WordIndex < NumWords && RemainingTriangles > 0; ++WordIndex)
		{
			uint32 Unbuilt = Entry.ActiveBits->GetData()[WordIndex] & ~Entry.BuiltBits->GetData()[WordIndex];

			while (Unbuilt != 0 && TakeSlot(Entry))
			{
				OutWork.Add({ EntryIndex, uint32(WordIndex) * NumBitsPerDWORD + FMath::CountTrailingZeros(Unbuilt), true });
				Unbuilt &= Unbuilt - 1;
				LastBuiltEntry = EntryIndex;
			}
		}
	}

	if (RemainingTriangles == 0 && LastBuiltEntry != INDEX_NONE)
	{
		BuildCursorEntry = (LastBuiltEntry + 1) % Entries.Num();
	}

	int32 NumRefitCandidates = 0;

	for (const FEntry& Entry : Entries)
	{
		NumRefitCandidates += (Entry.BuiltBits && Entry.bGathered) ? Entry.BuiltBits->CountSetBits() : 0;
	}

	if (CursorEntry >= Entries.Num())
	{
		CursorEntry = 0;
		CursorSlot = 0;
	}

	// Round-robin from the cursor; each candidate is visited at most once per call.
	int32 NumVisited = 0;

	while (NumVisited < NumRefitCandidates && RemainingTriangles > 0)
	{
		const FEntry& Entry = Entries[CursorEntry];

		if (Entry.BuiltBits && Entry.bGathered && int32(CursorSlot) < Entry.BuiltBits->Num())
		{
			bool bStopped = false;

			for (TConstSetBitIterator<> It(*Entry.BuiltBits, int32(CursorSlot)); It; ++It)
			{
				if (NumVisited >= NumRefitCandidates || !TakeSlot(Entry))
				{
					CursorSlot = uint32(It.GetIndex());
					bStopped = true;
					break;
				}

				OutWork.Add({ CursorEntry, uint32(It.GetIndex()), false });
				++NumVisited;
			}

			if (bStopped)
			{
				break;
			}
		}

		CursorEntry = (CursorEntry + 1) % Entries.Num();
		CursorSlot = 0;
	}
}

#if RHI_RAYTRACING

DECLARE_GPU_STAT(SkinningRayTracingCache);

DECLARE_STATS_GROUP(TEXT("SkinningRayTracingCache"), STATGROUP_SkinningRayTracingCache, STATCAT_Advanced);
DECLARE_MEMORY_STAT(TEXT("Page Memory"), STAT_SkinningRayTracingCache_PageMemory, STATGROUP_SkinningRayTracingCache);
DECLARE_MEMORY_STAT(TEXT("BLAS Memory"), STAT_SkinningRayTracingCache_BLASMemory, STATGROUP_SkinningRayTracingCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Active Slots"), STAT_SkinningRayTracingCache_ActiveSlots, STATGROUP_SkinningRayTracingCache);
DECLARE_DWORD_COUNTER_STAT(TEXT("Built Slots"), STAT_SkinningRayTracingCache_BuiltSlots, STATGROUP_SkinningRayTracingCache);

static int32 GSkinningRayTracingCacheMaxTrianglesPerFrame = 250000;
static FAutoConsoleVariableRef CVarSkinningRayTracingCacheMaxTrianglesPerFrame(
	TEXT("r.Skinning.RayTracingCache.MaxTrianglesPerFrame"),
	GSkinningRayTracingCacheMaxTrianglesPerFrame,
	TEXT("Maximum number of triangles skinned and submitted for BLAS build or refit by the instanced skinned mesh ray tracing cache per frame.\n")
	TEXT("Active slots that are not built are served first; the remaining budget round-robins over the built slots of entries gathered by the\n")
	TEXT("ray tracing gather in the previous frame. At least one slot is processed while any work exists. 0 = unlimited."),
	ECVF_RenderThreadSafe);

static int32 GSkinningRayTracingCacheRebuildInterval = 16;
static FAutoConsoleVariableRef CVarSkinningRayTracingCacheRebuildInterval(
	TEXT("r.Skinning.RayTracingCache.RebuildInterval"),
	GSkinningRayTracingCacheRebuildInterval,
	TEXT("Number of BLAS refits after which a ray tracing cache slot is rebuilt from scratch to restore BVH quality."),
	ECVF_RenderThreadSafe);

static int32 GSkinningRayTracingCachePageSizeMB = 16;
static FAutoConsoleVariableRef CVarSkinningRayTracingCachePageSizeMB(
	TEXT("r.Skinning.RayTracingCache.PageSizeMB"),
	GSkinningRayTracingCachePageSizeMB,
	TEXT("Size of the vertex buffer pages the ray tracing cache sub-allocates slot vertices from (1-512; typed views limit larger buffers).\n")
	TEXT("Slots larger than a page get their own page. Applied when the cache is created."),
	ECVF_RenderThreadSafe);

static int32 GSkinningRayTracingCachePageIdleFrames = 60;
static FAutoConsoleVariableRef CVarSkinningRayTracingCachePageIdleFrames(
	TEXT("r.Skinning.RayTracingCache.PageIdleFrames"),
	GSkinningRayTracingCachePageIdleFrames,
	TEXT("Frames a deactivated slot's vertex block and BLAS are kept for reuse, and an empty page is kept, before they are released.\n")
	TEXT("Pages: applied when the cache is created."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningRayTracingCacheAudit = 0;
static FAutoConsoleVariableRef CVarSkinningRayTracingCacheAudit(
	TEXT("r.Skinning.RayTracingCache.Audit"),
	GSkinningRayTracingCacheAudit,
	TEXT("Validates the ray tracing cache's slot, block, BLAS and view bookkeeping after every scene update and logs inconsistencies as errors."),
	ECVF_RenderThreadSafe);
#endif

class FSkinningRayTracingCacheCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningRayTracingCacheCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningRayTracingCacheCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_COMPRESSED_BONE_TRANSFORM_SRV(BoneTransforms)
		SHADER_PARAMETER_SRV(ByteAddressBuffer, SkinningHeaders)
		SHADER_PARAMETER_SRV(Buffer<uint>, SlotList)
		SHADER_PARAMETER_SRV(Buffer<float>, SourcePositions)
		SHADER_PARAMETER_SRV(Buffer<float4>, SourceTangents)
		SHADER_PARAMETER_SRV(Buffer<uint>, Weights)
		SHADER_PARAMETER_SRV(Buffer<uint>, WeightLookup)
		SHADER_PARAMETER_UAV(RWBuffer<uint>, OutVertices)
		SHADER_PARAMETER(uint32, PrimitiveIndex)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, VertexStride)
		SHADER_PARAMETER(uint32, SlotListOffset)
		SHADER_PARAMETER(uint32, WeightStride)
		SHADER_PARAMETER(uint32, MaxInfluences)
		SHADER_PARAMETER(uint32, WeightIndexSize)
		SHADER_PARAMETER(uint32, WeightSize)
		SHADER_PARAMETER(uint32, bVariableInfluences)
		SHADER_PARAMETER(uint32, bWriteTangents)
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
IMPLEMENT_GLOBAL_SHADER(FSkinningRayTracingCacheCS, "/Engine/Private/Skinning/SkinningRayTracingCache.usf", "SkinningRayTracingCacheCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningRayTracingCacheSkinPassParameters, )
	SHADER_PARAMETER_RDG_COMPRESSED_BONE_TRANSFORM_SRV(BoneTransforms)
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SkinningHeaders)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SlotList)
	RDG_BUFFER_ACCESS_ARRAY(Outputs)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningRayTracingCacheBuildPassParameters, )
	RDG_BUFFER_ACCESS(ScratchBuffer, ERHIAccess::UAVCompute)
	RDG_BUFFER_ACCESS_ARRAY(Inputs)
END_SHADER_PARAMETER_STRUCT()

namespace UE::SkinningRayTracingCache::Private
{
	// Position followed by two SNORM8x4 tangents, matching LocalVF's ELocalVertexFactoryFlags::TangentsInHitGroupVertexBuffer layout.
	constexpr uint32 BytesPerVertex = sizeof(FVector3f) + 2 * sizeof(uint32);

	/** Owned and built by the cache, so it bypasses the geometry manager's build requests and residency eviction. */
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

			static const FName DebugName(TEXT("SkinningRayTracingCache"));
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

struct FSkinningRayTracingCache::FEntry
{
	using FSkinnedRayTracingGeometry = UE::SkinningRayTracingCache::Private::FSkinnedRayTracingGeometry;

	explicit FEntry(uint32 BlockSize)
		: SlotTable(BlockSize)
	{
	}

	// Primitives sharing the entry. Never empty; the first one provides the skinning header.
	TArray<int32, TInlineAllocator<1>> Primitives;
	TOptional<FSkinningAssetBatchKey> BatchKey;

	int32 LODIndex = INDEX_NONE;
	uint32 NumVertices = 0;
	uint32 NumTrianglesPerSlot = 0;
	FSkinningCacheVertexLayout Layout;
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
	UE::SkinningRayTracingCache::Private::FRayTracingGeometryPool Geometries;

	// One bit per slot; only active slots can be built. A slot has view geometry (ViewSlots) exactly when it is built.
	TBitArray<> BuiltBits;
	TArray<FSkinningRayTracingSlot> ViewSlots;

	// Buffers of the pages holding the active slots' blocks, for the view.
	TArray<FRDGPooledBuffer*> PageBuffers;
};

FSkinningRayTracingCache::FSkinningRayTracingCache()
	: Storage(
		TEXT("SkinningRayTracingCache.Page"),
		uint32(FMath::Clamp(GSkinningRayTracingCachePageSizeMB, 1, 512)) * 1024u * 1024u,
		uint32(FMath::Max(GSkinningRayTracingCachePageIdleFrames, 0)))
{
}

FSkinningRayTracingCache::~FSkinningRayTracingCache() = default;

void FSkinningRayTracingCache::UpdatePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots)
{
	if (const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex))
	{
		const FEntry& Entry = *Entries[Primitive->EntryIndex];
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

void FSkinningRayTracingCache::RemovePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex)
{
	PendingPrimitives.Remove(PrimitiveIndex);
	DirtyInstancePrimitives.Remove(PrimitiveIndex);
	DirtyFallbackPrimitives.Remove(PrimitiveIndex);

	FPrimitive Primitive;

	if (Primitives.RemoveAndCopyValue(PrimitiveIndex, Primitive))
	{
		FEntry& Entry = *Entries[Primitive.EntryIndex];
		Entry.Primitives.RemoveSingleSwap(PrimitiveIndex);

		if (Entry.Primitives.IsEmpty())
		{
			RemoveEntry(Primitive.EntryIndex);
		}
	}
}

void FSkinningRayTracingCache::AddPrimitiveRecord(int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, int32 EntryIndex)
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

void FSkinningRayTracingCache::UpdatePendingPrimitives(FRHICommandListBase& RHICmdList)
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

FSkinningRayTracingCache::ECreateResult FSkinningRayTracingCache::AddPrimitive(FRHICommandListBase& RHICmdList, int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey, bool bReportsActiveSlots)
{
	if (const int32* BatchEntryIndex = BatchKey ? BatchEntries.Find(*BatchKey) : nullptr)
	{
		FEntry& Entry = *Entries[*BatchEntryIndex];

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
	TUniquePtr<FEntry> NewEntry = CreateEntry(RHICmdList, MeshObject, Result);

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

void FSkinningRayTracingCache::RemoveEntry(int32 EntryIndex)
{
	using namespace UE::SkinningRayTracingCache::Private;

	FEntry& Entry = *Entries[EntryIndex];
	const uint32 FrameNumber = GFrameNumberRenderThread;

	// Retire every slot; the entry has no primitives left, so nothing is regrouped.
	Entry.SlotTable.SetNumSlots(0, FrameNumber, [this, &Entry](uint32 Slot)
	{
		TotalBuiltSlots -= Entry.BuiltBits[Slot] ? 1 : 0;
	});

	TotalSlots -= Entry.ViewSlots.Num();
	ReconcileEntries.Remove(EntryIndex);

	if (Entry.BatchKey.IsSet())
	{
		const int32* BatchEntryIndex = BatchEntries.Find(Entry.BatchKey.GetValue());

		if (BatchEntryIndex && *BatchEntryIndex == EntryIndex)
		{
			BatchEntries.Remove(Entry.BatchKey.GetValue());
		}
	}

	// Keep the BLASes and blocks until the frame advances; views or recorded passes of this frame may reference them.
	RemovedEntries.Add({ MoveTemp(Entries[EntryIndex]), FrameNumber });
	Entries.RemoveAt(EntryIndex);
}

void FSkinningRayTracingCache::ReleaseRemovedEntries(uint32 FrameNumber)
{
	for (int32 Index = RemovedEntries.Num() - 1; Index >= 0; --Index)
	{
		FRemovedEntry& Removed = RemovedEntries[Index];

		if (Removed.RemovedFrame == FrameNumber)
		{
			continue;
		}

		FEntry& Entry = *Removed.Entry;
		Entry.SlotTable.ReleaseRetired(Storage, FrameNumber, 0, true, [this, &Entry](int32 Payload)
		{
			TotalGeometryBytes -= Entry.Geometries.Release(Payload);
		});

		RemovedEntries.RemoveAtSwap(Index, EAllowShrinking::No);
	}
}

void FSkinningRayTracingCache::ResizeEntry(int32 EntryIndex, uint32 NumSlots)
{
	using namespace UE::SkinningRayTracingCache::Private;

	FEntry& Entry = *Entries[EntryIndex];
	const uint32 OldNumSlots = Entry.SlotTable.GetNumSlots();
	bool bBuiltSlotsChanged = false;

	Entry.SlotTable.SetNumSlots(NumSlots, GFrameNumberRenderThread, [this, &Entry, &bBuiltSlotsChanged](uint32 Slot)
	{
		if (Entry.BuiltBits[Slot])
		{
			Entry.BuiltBits[Slot] = false;
			Entry.ViewSlots[Slot].Geometry = nullptr;
			--TotalBuiltSlots;
			bBuiltSlotsChanged = true;
		}
	});

	Entry.BuiltBits.SetNum(int32(NumSlots), false);
	Entry.ViewSlots.SetNum(NumSlots);
	TotalSlots = TotalSlots - OldNumSlots + NumSlots;

	Entry.PageBuffers.Reset();
	for (const FSkinningCacheSlotTable::FPageUse& PageUse : Entry.SlotTable.GetPageUses())
	{
		Entry.PageBuffers.Add(Storage.GetPooledBuffer(PageUse.PageIndex));
	}

	if (!Entry.bReportsActiveSlots)
	{
		Entry.SlotTable.SetAllRequested();
	}

	if (Entry.SlotTable.NeedsReconcile())
	{
		ReconcileEntries.Add(EntryIndex);
	}

	// Grouping depends on the slot count; regrouping also refreshes the fallback instances.
	for (int32 PrimitiveIndex : Entry.Primitives)
	{
		DirtyInstancePrimitives.Add(PrimitiveIndex);
	}

	if (bBuiltSlotsChanged)
	{
		MarkBuiltSlotsChanged(Entry);
	}
}

void FSkinningRayTracingCache::SetRequestedActiveSlots(int32 PrimitiveIndex, const FSkinningActiveSlotBits& Requested)
{
	const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex);

	if (!Primitive)
	{
		return;
	}

	FEntry& Entry = *Entries[Primitive->EntryIndex];

	if (Entry.bReportsActiveSlots)
	{
		Entry.SlotTable.SetRequested(Requested);

		if (Entry.SlotTable.NeedsReconcile())
		{
			ReconcileEntries.Add(Primitive->EntryIndex);
		}
	}
}

void FSkinningRayTracingCache::ReconcileEntry(FRHICommandListBase& RHICmdList, int32 EntryIndex)
{
	using namespace UE::SkinningRayTracingCache::Private;

	FEntry& Entry = *Entries[EntryIndex];
	bool bBuiltSlotsChanged = false;
	int32 NumActivated = 0;
	int32 NumDeactivated = 0;

	const auto CreateGeometry = [this, &RHICmdList, &Entry](uint32 Slot, const FSkinningCacheBlock& Block) -> int32
	{
		const uint64 BytesBefore = Entry.Geometries.GetBytes();
		const int32 Payload = Entry.Geometries.Create(RHICmdList, Entry.GeometryTemplate, Storage.GetBuffer(Block.PageIndex), Block.Offset, Entry.LODIndex, Slot);
		TotalGeometryBytes += Entry.Geometries.GetBytes() - BytesBefore;
		return Payload;
	};

	Entry.SlotTable.Reconcile(RHICmdList, Storage, GFrameNumberRenderThread, CreateGeometry,
		[&NumActivated](uint32 Slot, bool bReusedPayload)
		{
			// Activated slots start unbuilt: a reused BLAS still holds its previous slot's vertices.
			++NumActivated;
		},
		[this, &Entry, &bBuiltSlotsChanged, &NumDeactivated](uint32 Slot)
		{
			++NumDeactivated;

			if (Entry.BuiltBits[Slot])
			{
				Entry.BuiltBits[Slot] = false;
				Entry.ViewSlots[Slot].Geometry = nullptr;
				--TotalBuiltSlots;
				bBuiltSlotsChanged = true;
			}
		});

	if (NumActivated > 0 || NumDeactivated > 0)
	{
		Entry.PageBuffers.Reset();
		for (const FSkinningCacheSlotTable::FPageUse& PageUse : Entry.SlotTable.GetPageUses())
		{
			Entry.PageBuffers.Add(Storage.GetPooledBuffer(PageUse.PageIndex));
		}
	}

	if (Entry.SlotTable.NeedsReconcile() && !bReportedAllocationFailure)
	{
		bReportedAllocationFailure = true;
		UE_LOGF(LogRenderer, Warning, "Skinning ray tracing cache: failed to allocate %u bytes of vertex storage or a BLAS; affected slots use static ray tracing geometry and are retried with a backoff of up to %u frames.", Entry.SlotTable.GetBlockSize(), FSkinningCacheSlotTable::MaxActivationBackoff);
	}

	if (bBuiltSlotsChanged)
	{
		MarkBuiltSlotsChanged(Entry);
	}
}

void FSkinningRayTracingCache::MarkBuiltSlotsChanged(FEntry& Entry)
{
	for (int32 PrimitiveIndex : Entry.Primitives)
	{
		DirtyFallbackPrimitives.Add(PrimitiveIndex);
	}
}

void FSkinningRayTracingCache::MarkInstancesDirty(int32 PrimitiveIndex)
{
	if (Primitives.Contains(PrimitiveIndex))
	{
		DirtyInstancePrimitives.Add(PrimitiveIndex);
	}
}

void FSkinningRayTracingCache::UpdateInstanceGroups(TFunctionRef<const FInstanceSceneDataBuffers*(int32 PrimitiveIndex)> GetInstanceData)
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

void FSkinningRayTracingCache::UpdateFallbackInstances(FPrimitive& Primitive) const
{
	const FEntry& Entry = *Entries[Primitive.EntryIndex];
	const int32 NumSlots = Entry.ViewSlots.Num();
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
		if (First != End && (Slot == NumSlots || !Entry.ViewSlots[Slot].Geometry))
		{
			Primitive.FallbackInstanceIndices.Append(MakeArrayView(Primitive.InstanceIndices).Slice(First, End - First));
		}
	}
}

void FSkinningRayTracingCache::Update(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef SkinningHeaders, FRDGBufferSRVRef BoneTransforms)
{
	using namespace UE::SkinningRayTracingCache::Private;

	const uint32 FrameNumber = GFrameNumberRenderThread;

	// Active slot changes, including retries of earlier allocation failures.
	for (auto It = ReconcileEntries.CreateIterator(); It; ++It)
	{
		ReconcileEntry(GraphBuilder.RHICmdList, *It);

		if (!Entries[*It]->SlotTable.NeedsReconcile())
		{
			It.RemoveCurrent();
		}
	}

	if (LastReleaseFrame != FrameNumber)
	{
		LastReleaseFrame = FrameNumber;
		ReleaseRemovedEntries(FrameNumber);
		const uint32 IdleFrames = uint32(FMath::Max(GSkinningRayTracingCachePageIdleFrames, 0));

		for (TUniquePtr<FEntry>& EntryPtr : Entries)
		{
			FEntry& Entry = *EntryPtr;
			Entry.SlotTable.ReleaseRetired(Storage, FrameNumber, IdleFrames, false, [this, &Entry](int32 Payload)
			{
				TotalGeometryBytes -= Entry.Geometries.Release(Payload);
			});
		}

		// After the pairs, whose blocks keep their pages in use.
		Storage.Tick();
	}

	if (LastScheduledFrame != FrameNumber && !Entries.IsEmpty())
	{
		LastScheduledFrame = FrameNumber;

		// Indexed like Entries; the views are only valid during this scheduling call.
		TArray<FSkinningRayTracingScheduler::FEntry, SceneRenderingAllocator> ScheduleEntries;
		ScheduleEntries.SetNum(Entries.GetMaxIndex());

		for (TSparseArray<TUniquePtr<FEntry>>::TConstIterator It(Entries); It; ++It)
		{
			const FEntry& Entry = **It;
			FSkinningRayTracingScheduler::FEntry& ScheduleEntry = ScheduleEntries[It.GetIndex()];
			ScheduleEntry.ActiveBits = &Entry.SlotTable.GetActiveBits();
			ScheduleEntry.BuiltBits = &Entry.BuiltBits;
			ScheduleEntry.NumTrianglesPerSlot = Entry.NumTrianglesPerSlot;

			// Only refits use this, so entries without built slots skip the scan.
			ScheduleEntry.bGathered = Entry.BuiltBits.Find(true) != INDEX_NONE && Algo::AnyOf(Entry.Primitives, [this, FrameNumber](int32 PrimitiveIndex)
			{
				return FrameNumber - LastGatheredFrames[PrimitiveIndex] <= 1u;
			});
		}

		TArray<FSkinningRayTracingScheduler::FWork> Work;
		Scheduler.Schedule(ScheduleEntries, uint32(FMath::Max(GSkinningRayTracingCacheMaxTrianglesPerFrame, 0)), Work);

		if (!Work.IsEmpty())
		{
			RecordPasses(GraphBuilder, SkinningHeaders, BoneTransforms, Work);
		}
	}

	for (int32 PrimitiveIndex : DirtyFallbackPrimitives)
	{
		UpdateFallbackInstances(Primitives.FindChecked(PrimitiveIndex));
	}
	DirtyFallbackPrimitives.Reset();

	uint64 TotalActiveSlots = 0;
	for (const TUniquePtr<FEntry>& Entry : Entries)
	{
		TotalActiveSlots += Entry->SlotTable.GetNumActiveSlots();
	}

	const uint64 PageBytes = Storage.GetAllocator().GetPageBytes();
	SET_MEMORY_STAT(STAT_SkinningRayTracingCache_PageMemory, PageBytes);
	SET_MEMORY_STAT(STAT_SkinningRayTracingCache_BLASMemory, TotalGeometryBytes);
	SET_DWORD_STAT(STAT_SkinningRayTracingCache_ActiveSlots, uint32(TotalActiveSlots));
	SET_DWORD_STAT(STAT_SkinningRayTracingCache_BuiltSlots, uint32(TotalBuiltSlots));

#if !UE_BUILD_SHIPPING
	if (GSkinningRayTracingCacheAudit)
	{
		Audit();
	}
#endif
}

void FSkinningRayTracingCache::RecordPasses(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef SkinningHeaders, FRDGBufferSRVRef BoneTransforms, TConstArrayView<FSkinningRayTracingScheduler::FWork> Work)
{
	using namespace UE::SkinningRayTracingCache::Private;

	RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningRayTracingCache, "SkinningRayTracingCache");

	struct FSlotRecord
	{
		FEntry* Entry = nullptr;
		int32 EntryIndex = INDEX_NONE;
		int32 PageIndex = INDEX_NONE;
		uint32 Slot = 0;
		bool bInitialBuild = false;
	};

	TArray<FSlotRecord, SceneRenderingAllocator> Records;
	Records.Reserve(Work.Num());

	for (const FSkinningRayTracingScheduler::FWork& Item : Work)
	{
		FEntry& Entry = *Entries[Item.EntryIndex];
		Records.Add({ &Entry, Item.EntryIndex, Entry.SlotTable.GetSlot(Item.Slot).Block.PageIndex, Item.Slot, Item.bInitialBuild });
	}

	// One dispatch per entry and page needs their slots contiguous in the slot list.
	Algo::Sort(Records, [](const FSlotRecord& A, const FSlotRecord& B)
	{
		return A.EntryIndex != B.EntryIndex ? A.EntryIndex < B.EntryIndex : A.PageIndex < B.PageIndex;
	});

	TArray<FDispatch, FRDGArrayAllocator>& Dispatches = *GraphBuilder.AllocObject<TArray<FDispatch, FRDGArrayAllocator>>();
	TArray<uint32, FRDGArrayAllocator>& SlotList = *GraphBuilder.AllocObject<TArray<uint32, FRDGArrayAllocator>>();
	TArray<FRayTracingGeometryBuildParams, FRDGArrayAllocator>& BuildParams = *GraphBuilder.AllocObject<TArray<FRayTracingGeometryBuildParams, FRDGArrayAllocator>>();
	TMap<int32, FRDGBufferRef> RegisteredPages;

	FSkinningRayTracingCacheSkinPassParameters* SkinPassParameters = GraphBuilder.AllocParameters<FSkinningRayTracingCacheSkinPassParameters>();
	FSkinningRayTracingCacheBuildPassParameters* BuildPassParameters = GraphBuilder.AllocParameters<FSkinningRayTracingCacheBuildPassParameters>();

	const uint64 ScratchAlignment = FMath::Max<uint64>(GRHIRayTracingScratchBufferAlignment, 1);
	const uint32 RebuildInterval = uint32(FMath::Max(GSkinningRayTracingCacheRebuildInterval, 1));
	const uint32 FrameNumber = GFrameNumberRenderThread;
	uint64 ScratchSize = 0;
	BuildParams.Reserve(Records.Num());
	SlotList.Reserve(Records.Num() * 2);

	for (const FSlotRecord& Record : Records)
	{
		FEntry& Entry = *Record.Entry;
		const FSkinningCacheSlotTable::FSlot& SlotData = Entry.SlotTable.GetSlot(Record.Slot);

		if (Dispatches.IsEmpty() || Dispatches.Last().Entry != &Entry || Dispatches.Last().PageIndex != Record.PageIndex)
		{
			FRDGBufferRef& PageBuffer = RegisteredPages.FindOrAdd(Record.PageIndex);

			if (!PageBuffer)
			{
				PageBuffer = GraphBuilder.RegisterExternalBuffer(Storage.GetPooledBuffer(Record.PageIndex));
				SkinPassParameters->Outputs.Emplace(PageBuffer, ERHIAccess::UAVCompute);
				BuildPassParameters->Inputs.Emplace(PageBuffer, ERHIAccess::SRVCompute);
			}

			// The entry's primitive list can change before the pass executes, so capture the header owner now.
			Dispatches.Add({ &Entry, Storage.GetUAV(Record.PageIndex), Record.PageIndex, uint32(Entry.Primitives[0]), uint32(SlotList.Num() / 2), 0 });
		}

		SlotList.Add(Record.Slot);
		SlotList.Add(SlotData.Block.Offset / sizeof(uint32));
		++Dispatches.Last().NumSlots;

		// The BLAS was created over this block, so builds never rebind its vertex buffer.
		FEntry::FSkinnedRayTracingGeometry& Geometry = Entry.Geometries.Get(SlotData.Payload);
		const bool bRebuild = Record.bInitialBuild || Geometry.NumUpdatesSinceLastBuild >= RebuildInterval;

		FRayTracingGeometryBuildParams& Params = BuildParams.AddDefaulted_GetRef();
		Params.Geometry = Geometry.GetRHI();
		Params.BuildMode = bRebuild ? EAccelerationStructureBuildMode::Build : EAccelerationStructureBuildMode::Update;

		const FRayTracingAccelerationStructureSize& SizeInfo = Geometry.GetSizeInfo();
		ScratchSize += Align(bRebuild ? SizeInfo.BuildScratchSize : SizeInfo.UpdateScratchSize, ScratchAlignment);

		Geometry.NumUpdatesSinceLastBuild = bRebuild ? 0 : Geometry.NumUpdatesSinceLastBuild + 1;
		Geometry.LastUpdatedFrame = FrameNumber;
		Geometry.SetRequiresBuild(false);

		if (Record.bInitialBuild)
		{
			Entry.BuiltBits[Record.Slot] = true;
			Entry.ViewSlots[Record.Slot].Geometry = &Geometry;
			++TotalBuiltSlots;
			MarkBuiltSlotsChanged(Entry);
		}
	}

	SkinPassParameters->BoneTransforms = BoneTransforms;
	SkinPassParameters->SkinningHeaders = SkinningHeaders;
	SkinPassParameters->SlotList = GraphBuilder.CreateSRV(
		CreateUploadBuffer(GraphBuilder, TEXT("SkinningRayTracingCache.SlotList"), MakeConstArrayView(SlotList), ERDGInitialDataFlags::NoCopy),
		PF_R32_UINT);

	TShaderMapRef<FSkinningRayTracingCacheCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	{
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("Skin (%d slots)", Records.Num()),
			SkinPassParameters,
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			[SkinPassParameters, ComputeShader, &Dispatches](FRHIComputeCommandList& RHICmdList)
		{
			FSkinningRayTracingCacheCS::FParameters Parameters;
			Parameters.BoneTransforms = SkinPassParameters->BoneTransforms->GetRHI();
			Parameters.SkinningHeaders = SkinPassParameters->SkinningHeaders->GetRHI();
			Parameters.SlotList = SkinPassParameters->SlotList->GetRHI();

			for (const FDispatch& Dispatch : Dispatches)
			{
				const FEntry& Entry = *Dispatch.Entry;
				Parameters.SourcePositions = Entry.SourcePositions;
				Parameters.SourceTangents = Entry.SourceTangents;
				Parameters.Weights = Entry.Weights;
				Parameters.WeightLookup = Entry.WeightLookup;
				Parameters.OutVertices = Dispatch.OutputUAV;
				Parameters.PrimitiveIndex = Dispatch.PrimitiveIndex;
				Parameters.NumVertices = Entry.NumVertices;
				Parameters.VertexStride = Entry.Layout.Stride / sizeof(uint32);
				Parameters.WeightStride = Entry.WeightStride;
				Parameters.MaxInfluences = Entry.MaxInfluences;
				Parameters.WeightIndexSize = Entry.WeightIndexSize;
				Parameters.WeightSize = Entry.WeightSize;
				Parameters.bVariableInfluences = Entry.bVariableInfluences ? 1u : 0u;
				Parameters.bWriteTangents = Entry.Layout.bTangents ? 1u : 0u;

				const uint32 NumVertexGroups = FMath::DivideAndRoundUp(Entry.NumVertices, FSkinningRayTracingCacheCS::ThreadGroupSize);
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

	FRDGBufferDesc ScratchBufferDesc;
	ScratchBufferDesc.Usage = EBufferUsageFlags::RayTracingScratch | EBufferUsageFlags::StructuredBuffer;
	ScratchBufferDesc.BytesPerElement = uint32(ScratchAlignment);
	ScratchBufferDesc.NumElements = uint32(FMath::DivideAndRoundUp<uint64>(FMath::Max<uint64>(ScratchSize, 1), ScratchAlignment));
	BuildPassParameters->ScratchBuffer = GraphBuilder.CreateBuffer(ScratchBufferDesc, TEXT("SkinningRayTracingCache.BuildScratch"));

	{
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("Build (%d BLAS)", BuildParams.Num()),
			BuildPassParameters,
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			[BuildPassParameters, &BuildParams](FRHIComputeCommandList& RHICmdList)
		{
			FRHIBufferRange ScratchBufferRange;
			ScratchBufferRange.Buffer = BuildPassParameters->ScratchBuffer->GetRHI();
			ScratchBufferRange.Offset = 0;
			RHICmdList.BuildAccelerationStructures(BuildParams, ScratchBufferRange);
		});
	}
}

FSkinningRayTracingView FSkinningRayTracingCache::GetView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const
{
	const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex);

	if (!Primitive || Primitive->MeshObject != MeshObject)
	{
		return {};
	}

	const FEntry& Entry = *Entries[Primitive->EntryIndex];

	// Not grouped for the current slot count yet.
	if (Primitive->SlotOffsets.Num() != Entry.ViewSlots.Num() + 2)
	{
		return {};
	}

	LastGatheredFrames[PrimitiveIndex] = GFrameNumberRenderThread;

	FSkinningRayTracingView View;
	View.Slots = Entry.ViewSlots;
	View.InstanceIndices = Primitive->InstanceIndices;
	View.SlotOffsets = Primitive->SlotOffsets;
	View.FallbackInstanceIndices = Primitive->FallbackInstanceIndices;
	View.VertexBuffers = Entry.PageBuffers;
	View.VertexFactoryUniformBuffer = Entry.UniformBuffer.GetReference();
	View.LODIndex = Entry.LODIndex;
	return View;
}

TUniquePtr<FSkinningRayTracingCache::FEntry> FSkinningRayTracingCache::CreateEntry(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, ECreateResult& OutResult) const
{
	using namespace UE::SkinningRayTracingCache::Private;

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

	FSkinningCacheVertexLayout Layout;
	Layout.Stride = BytesPerVertex;
	Layout.bTangents = true;

	const uint32 NumVertices = LODData.GetNumVertices();
	TUniquePtr<FEntry> Entry = MakeUnique<FEntry>(Align(NumVertices * Layout.Stride, FSkinningCacheBlockAllocator::Alignment));
	Entry->LODIndex = LODIndex;
	Entry->NumVertices = NumVertices;
	Entry->Layout = Layout;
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
		Segment.VertexBufferStride = Layout.Stride;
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

void FSkinningRayTracingCache::Audit() const
{
	using namespace UE::SkinningRayTracingCache::Private;

	TArray<FString> Errors;
	Storage.GetAllocator().Validate(Errors);

	uint64 UsedBytes = 0;
	uint64 NumBuiltSlots = 0;
	uint64 NumSlots = 0;
	uint64 GeometryBytes = 0;

	for (TSparseArray<TUniquePtr<FEntry>>::TConstIterator It(Entries); It; ++It)
	{
		const FEntry& Entry = **It;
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

		if (Entry.ViewSlots.Num() != int32(SlotTable.GetNumSlots()) || Entry.BuiltBits.Num() != int32(SlotTable.GetNumSlots()))
		{
			AddError(FString::Printf(TEXT("view slots %d / built bits %d for %u slots"), Entry.ViewSlots.Num(), Entry.BuiltBits.Num(), SlotTable.GetNumSlots()));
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
				if (Segment.VertexBuffer != Storage.GetBuffer(Block.PageIndex) || Segment.VertexBufferOffset != Block.Offset)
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
			const FRayTracingGeometry* ViewGeometry = Entry.ViewSlots[Slot].Geometry;

			if (bBuilt && !bActive)
			{
				AddError(FString::Printf(TEXT("slot %u is built but inactive"), Slot));
			}

			if (bActive)
			{
				const FSkinningCacheSlotTable::FSlot& SlotData = SlotTable.GetSlot(Slot);
				CheckGeometry(SlotData.Payload, SlotData.Block, *FString::Printf(TEXT("slot %u"), Slot));
				UsedBytes += SlotData.Block.Size;

				const FRayTracingGeometry* Expected = bBuilt && Entry.Geometries.IsValidIndex(SlotData.Payload) ? &Entry.Geometries.Get(SlotData.Payload) : nullptr;
				if (ViewGeometry != Expected)
				{
					AddError(FString::Printf(TEXT("slot %u view geometry does not match its built state (built %d)"), Slot, bBuilt ? 1 : 0));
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

			if (DirtyInstancePrimitives.Contains(PrimitiveIndex) || Primitive.SlotOffsets.Num() != Entry.ViewSlots.Num() + 2)
			{
				continue;
			}

			uint32 NumExpected = Primitive.SlotOffsets.Last() - Primitive.SlotOffsets[Entry.ViewSlots.Num()];
			for (int32 Slot = 0; Slot < Entry.ViewSlots.Num(); ++Slot)
			{
				NumExpected += Entry.ViewSlots[Slot].Geometry ? 0u : Primitive.SlotOffsets[Slot + 1] - Primitive.SlotOffsets[Slot];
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
		const FEntry& Entry = *Removed.Entry;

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

	if (UsedBytes != Storage.GetAllocator().GetUsedBytes())
	{
		Errors.Add(FString::Printf(TEXT("slot and retired blocks use %llu bytes, allocator reports %llu"), UsedBytes, Storage.GetAllocator().GetUsedBytes()));
	}

	if (NumBuiltSlots != TotalBuiltSlots || NumSlots != TotalSlots || GeometryBytes != TotalGeometryBytes)
	{
		Errors.Add(FString::Printf(TEXT("totals: built %llu/%llu, slots %llu/%llu, geometry bytes %llu/%llu"),
			NumBuiltSlots, TotalBuiltSlots, NumSlots, TotalSlots, GeometryBytes, TotalGeometryBytes));
	}

	constexpr int32 MaxLoggedErrors = 16;

	for (int32 Index = 0; Index < FMath::Min(Errors.Num(), MaxLoggedErrors); ++Index)
	{
		UE_LOGF(LogRenderer, Error, "SkinningRayTracingCache audit: %ls", *Errors[Index]);
	}

	if (Errors.Num() > MaxLoggedErrors)
	{
		UE_LOGF(LogRenderer, Error, "SkinningRayTracingCache audit: %d more errors (%d total).", Errors.Num() - MaxLoggedErrors, Errors.Num());
	}
}

#endif // !UE_BUILD_SHIPPING

#endif // RHI_RAYTRACING
