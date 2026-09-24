// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningRayTracingCache.h"

#if RHI_RAYTRACING
#include "Algo/StableSort.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "InstanceDataSceneProxy.h"
#include "LocalVertexFactory.h"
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

	const auto TakeSlots = [&RemainingTriangles, &bScheduledAny](const FEntry& Entry, uint64 NumAvailableSlots) -> uint32
	{
		const uint64 NumTrianglesPerSlot = FMath::Max(Entry.NumTrianglesPerSlot, 1u);
		uint64 NumSlots = FMath::Min(NumAvailableSlots, RemainingTriangles / NumTrianglesPerSlot);

		if (NumSlots == 0 && !bScheduledAny)
		{
			NumSlots = 1;
		}

		RemainingTriangles -= FMath::Min(RemainingTriangles, NumSlots * NumTrianglesPerSlot);
		bScheduledAny |= NumSlots > 0;
		return uint32(NumSlots);
	};

	const auto HasBudget = [&RemainingTriangles, &bScheduledAny]
	{
		return RemainingTriangles > 0 || !bScheduledAny;
	};

	uint64 NumBuiltSlots = 0;

	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		const FEntry& Entry = Entries[EntryIndex];

		if (!Entry.bActive)
		{
			continue;
		}

		NumBuiltSlots += Entry.NumBuiltSlots;

		if (Entry.NumBuiltSlots < Entry.NumSlots && HasBudget())
		{
			if (const uint32 NumSlots = TakeSlots(Entry, Entry.NumSlots - Entry.NumBuiltSlots))
			{
				OutWork.Add({ EntryIndex, Entry.NumBuiltSlots, NumSlots, true });
			}
		}
	}

	if (CursorEntry >= Entries.Num())
	{
		CursorEntry = 0;
		CursorSlot = 0;
	}

	uint64 NumVisitedSlots = 0;

	while (NumVisitedSlots < NumBuiltSlots && HasBudget())
	{
		const FEntry& Entry = Entries[CursorEntry];

		if (Entry.bActive && CursorSlot < Entry.NumBuiltSlots)
		{
			const uint32 NumSlots = TakeSlots(Entry, FMath::Min<uint64>(Entry.NumBuiltSlots - CursorSlot, NumBuiltSlots - NumVisitedSlots));

			if (NumSlots == 0)
			{
				break;
			}

			OutWork.Add({ CursorEntry, CursorSlot, NumSlots, false });
			CursorSlot += NumSlots;
			NumVisitedSlots += NumSlots;

			if (CursorSlot < Entry.NumBuiltSlots)
			{
				continue;
			}
		}

		CursorEntry = (CursorEntry + 1) % Entries.Num();
		CursorSlot = 0;
	}
}

#if RHI_RAYTRACING

DECLARE_GPU_STAT(SkinningRayTracingCache);

static int32 GSkinningRayTracingCacheMaxTrianglesPerFrame = 250000;
static FAutoConsoleVariableRef CVarSkinningRayTracingCacheMaxTrianglesPerFrame(
	TEXT("r.Skinning.RayTracingCache.MaxTrianglesPerFrame"),
	GSkinningRayTracingCacheMaxTrianglesPerFrame,
	TEXT("Maximum number of triangles skinned and submitted for BLAS build or refit by the instanced skinned mesh ray tracing cache per frame.\n")
	TEXT("Only entries requested by the ray tracing gather in the current or previous frame are processed. Slots that were never built are served first;\n")
	TEXT("the remaining budget round-robins over their built slots. At least one slot is processed while any work exists. 0 = unlimited."),
	ECVF_RenderThreadSafe);

static int32 GSkinningRayTracingCacheRebuildInterval = 16;
static FAutoConsoleVariableRef CVarSkinningRayTracingCacheRebuildInterval(
	TEXT("r.Skinning.RayTracingCache.RebuildInterval"),
	GSkinningRayTracingCacheRebuildInterval,
	TEXT("Number of BLAS refits after which a ray tracing cache slot is rebuilt from scratch to restore BVH quality."),
	ECVF_RenderThreadSafe);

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
		SHADER_PARAMETER_UAV(RWBuffer<float>, OutPositions)
		SHADER_PARAMETER_UAV(RWBuffer<float4>, OutTangents)
		SHADER_PARAMETER(uint32, PrimitiveIndex)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, PositionSlotStride)
		SHADER_PARAMETER(uint32, TangentSlotStride)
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
	constexpr EPixelFormat TangentFormat = PF_R8G8B8A8_SNORM;
	constexpr uint32 TangentBytesPerVertex = 2 * sizeof(uint32);
	constexpr uint32 PositionBytesPerVertex = sizeof(FVector3f);

	// D3D12 binds BLAS vertex buffers to hit groups as raw views, which need 16 byte aligned offsets.
	constexpr uint32 PositionSlotAlignment = 16;

	// Covers the strictest typed buffer view offset alignment across RHIs (Vulkan minTexelBufferOffsetAlignment).
	constexpr uint32 TangentSlotAlignment = 256;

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
}

struct FSkinningRayTracingCache::FEntry
{
	~FEntry()
	{
		for (TUniquePtr<UE::SkinningRayTracingCache::Private::FSkinnedRayTracingGeometry>& Geometry : Geometries)
		{
			Geometry->ReleaseResource();
		}
	}

	// Primitives sharing the entry. Never empty; the first one provides the skinning header.
	TArray<int32, TInlineAllocator<1>> Primitives;
	TOptional<FSkinningAssetBatchKey> BatchKey;

	uint32 NumSlots = 0;
	int32 LODIndex = INDEX_NONE;
	uint32 NumVertices = 0;
	uint32 PositionSlotStride = 0;
	uint32 TangentSlotStride = 0;

	FShaderResourceViewRHIRef SourcePositions;
	FShaderResourceViewRHIRef SourceTangents;
	FShaderResourceViewRHIRef WeightLookup;
	FShaderResourceViewRHIRef Weights;
	uint32 WeightStride = 0;
	uint32 MaxInfluences = 0;
	uint32 WeightIndexSize = 0;
	uint32 WeightSize = 0;
	bool bVariableInfluences = false;

	TRefCountPtr<FRDGPooledBuffer> PositionBuffer;
	TRefCountPtr<FRDGPooledBuffer> TangentBuffer;
	FUnorderedAccessViewRHIRef PositionUAV;
	FUnorderedAccessViewRHIRef TangentUAV;

	TArray<TUniquePtr<UE::SkinningRayTracingCache::Private::FSkinnedRayTracingGeometry>> Geometries;
	TArray<FShaderResourceViewRHIRef> TangentSRVs;
	TArray<TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>> UniformBuffers;
	TArray<FSkinningRayTracingSlot> Slots;

	// Written on the render thread when a slot's first build is recorded; read by the ray tracing gather.
	std::atomic<uint32> NumBuiltSlots = 0;

	// Written by the ray tracing gather; read on the render thread to skip entries ray tracing did not request.
	mutable std::atomic<uint32> LastGatherFrame = 0;
};

FSkinningRayTracingCache::FSkinningRayTracingCache() = default;
FSkinningRayTracingCache::~FSkinningRayTracingCache() = default;

void FSkinningRayTracingCache::UpdatePrimitive(FRDGBuilder& GraphBuilder, int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey)
{
	if (const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex))
	{
		const FEntry& Entry = *Entries[Primitive->EntryIndex];
		const bool bSameBatch = BatchKey ? (Entry.BatchKey.IsSet() && Entry.BatchKey.GetValue() == *BatchKey) : !Entry.BatchKey.IsSet();

		if (Primitive->MeshObject == MeshObject && Entry.NumSlots == NumSlots && bSameBatch)
		{
			return;
		}
	}

	RemovePrimitive(GraphBuilder, PrimitiveIndex);

	if (NumSlots == 0 || MeshObject == nullptr || !IsRayTracingEnabled())
	{
		return;
	}

	if (AddPrimitive(GraphBuilder.RHICmdList, PrimitiveIndex, *MeshObject, NumSlots, BatchKey) == ECreateResult::NotReady)
	{
		FPendingPrimitive& Pending = PendingPrimitives.Add(PrimitiveIndex, { MeshObject, NumSlots });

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

	FPrimitive Primitive;

	if (Primitives.RemoveAndCopyValue(PrimitiveIndex, Primitive))
	{
		FEntry& Entry = *Entries[Primitive.EntryIndex];
		Entry.Primitives.RemoveSingleSwap(PrimitiveIndex);

		if (Entry.Primitives.IsEmpty())
		{
			RemoveEntry(GraphBuilder, Primitive.EntryIndex);
		}
	}
}

void FSkinningRayTracingCache::UpdatePendingPrimitives(FRHICommandListBase& RHICmdList)
{
	for (auto It = PendingPrimitives.CreateIterator(); It; ++It)
	{
		const FPendingPrimitive& Pending = It.Value();

		if (AddPrimitive(RHICmdList, It.Key(), *Pending.MeshObject, Pending.NumSlots, Pending.BatchKey.GetPtrOrNull()) != ECreateResult::NotReady)
		{
			It.RemoveCurrent();
		}
	}
}

FSkinningRayTracingCache::ECreateResult FSkinningRayTracingCache::AddPrimitive(FRHICommandListBase& RHICmdList, int32 PrimitiveIndex, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, const FSkinningAssetBatchKey* BatchKey)
{
	if (const int32* BatchEntryIndex = BatchKey ? BatchEntries.Find(*BatchKey) : nullptr)
	{
		FEntry& Entry = *Entries[*BatchEntryIndex];

		if (Entry.NumSlots == NumSlots)
		{
			Entry.Primitives.Add(PrimitiveIndex);
			Primitives.Add(PrimitiveIndex, { &MeshObject, *BatchEntryIndex });
			DirtyInstancePrimitives.Add(PrimitiveIndex);
			return ECreateResult::Created;
		}
	}

	ECreateResult Result = ECreateResult::Unsupported;
	TUniquePtr<FEntry> Entry = CreateEntry(RHICmdList, MeshObject, NumSlots, Result);

	if (!Entry)
	{
		return Result;
	}

	Entry->Primitives.Add(PrimitiveIndex);

	if (BatchKey)
	{
		Entry->BatchKey = *BatchKey;
	}

	const FSkinningRayTracingScheduler::FEntry ScheduleEntry = { NumSlots, 0u, Entry->Geometries[0]->GetInitializer().TotalPrimitiveCount, false };
	const int32 EntryIndex = Entries.Add(MoveTemp(Entry));

	if (EntryIndex >= ScheduleEntries.Num())
	{
		ScheduleEntries.SetNum(EntryIndex + 1);
	}

	ScheduleEntries[EntryIndex] = ScheduleEntry;
	Primitives.Add(PrimitiveIndex, { &MeshObject, EntryIndex });
	DirtyInstancePrimitives.Add(PrimitiveIndex);

	// A resized batch gets a new entry; members still bound to the old one move over on their own update events.
	if (BatchKey)
	{
		BatchEntries.Add(*BatchKey, EntryIndex);
	}

	return ECreateResult::Created;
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
		const uint32 NumSlots = Entries[Primitive.EntryIndex]->NumSlots;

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
	}

	DirtyInstancePrimitives.Reset();
}

void FSkinningRayTracingCache::RemoveEntry(FRDGBuilder& GraphBuilder, int32 EntryIndex)
{
	const FEntry& Entry = *Entries[EntryIndex];

	if (Entry.BatchKey.IsSet())
	{
		const int32* BatchEntryIndex = BatchEntries.Find(Entry.BatchKey.GetValue());

		if (BatchEntryIndex && *BatchEntryIndex == EntryIndex)
		{
			BatchEntries.Remove(Entry.BatchKey.GetValue());
		}
	}

	// Passes and ray tracing views recorded into this graph may still reference the entry.
	GraphBuilder.AllocObject<TUniquePtr<FEntry>>(MoveTemp(Entries[EntryIndex]));
	Entries.RemoveAt(EntryIndex);
	ScheduleEntries[EntryIndex] = {};
}

TUniquePtr<FSkinningRayTracingCache::FEntry> FSkinningRayTracingCache::CreateEntry(FRHICommandListBase& RHICmdList, const FSkeletalMeshObject& MeshObject, uint32 NumSlots, ECreateResult& OutResult) const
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

	TUniquePtr<FEntry> Entry = MakeUnique<FEntry>();
	Entry->NumSlots = NumSlots;
	Entry->LODIndex = LODIndex;
	Entry->NumVertices = LODData.GetNumVertices();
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

	Entry->PositionSlotStride = Align(Entry->NumVertices * PositionBytesPerVertex, PositionSlotAlignment) / sizeof(float);

	Entry->PositionBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(float), NumSlots * Entry->PositionSlotStride), TEXT("SkinningRayTracingCache.Positions"));
	Entry->TangentSlotStride = Align(Entry->NumVertices * TangentBytesPerVertex, TangentSlotAlignment) / sizeof(uint32);
	Entry->TangentBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSlots * Entry->TangentSlotStride), TEXT("SkinningRayTracingCache.Tangents"));

	FRHIBuffer* PositionBufferRHI = Entry->PositionBuffer->GetRHI();
	FRHIBuffer* TangentBufferRHI = Entry->TangentBuffer->GetRHI();

	Entry->PositionUAV = RHICmdList.CreateUnorderedAccessView(PositionBufferRHI, FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_FLOAT));
	Entry->TangentUAV = RHICmdList.CreateUnorderedAccessView(TangentBufferRHI, FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(TangentFormat));

	FRayTracingGeometryInitializer Initializer;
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
		Segment.VertexBuffer = PositionBufferRHI;
		Segment.VertexBufferElementType = VET_Float3;
		Segment.VertexBufferStride = PositionBytesPerVertex;
		Segment.MaxVertices = Entry->NumVertices;
		Segment.FirstPrimitive = Section.BaseIndex / 3;
		Segment.NumPrimitives = Section.NumTriangles;
		Segment.bEnabled = !Section.bDisabled && Section.bVisibleInRayTracing;
		Initializer.TotalPrimitiveCount += Section.NumTriangles;
	}

	if (Initializer.TotalPrimitiveCount == 0)
	{
		return nullptr;
	}

	FLocalVertexFactoryUniformShaderParameters UniformParameters;
	GetLocalVFUniformShaderParameters(UniformParameters, &LocalVertexFactory, 0, nullptr, 0, 0);

	static const FName DebugName(TEXT("SkinningRayTracingCache"));

	Entry->Geometries.Reserve(NumSlots);
	Entry->TangentSRVs.Reserve(NumSlots);
	Entry->UniformBuffers.Reserve(NumSlots);
	Entry->Slots.Reserve(NumSlots);

	for (uint32 Slot = 0; Slot < NumSlots; ++Slot)
	{
		for (FRayTracingGeometrySegment& Segment : Initializer.Segments)
		{
			Segment.VertexBufferOffset = Slot * Entry->PositionSlotStride * sizeof(float);
		}

		Initializer.DebugName = FDebugName(DebugName, int32(Slot));

		FSkinnedRayTracingGeometry& Geometry = *Entry->Geometries.Emplace_GetRef(MakeUnique<FSkinnedRayTracingGeometry>());
		Geometry.LODIndex = int8(LODIndex);
		Geometry.SetInitializer(Initializer);
		Geometry.InitResource(RHICmdList);

		FShaderResourceViewRHIRef& TangentSRV = Entry->TangentSRVs.Emplace_GetRef(RHICmdList.CreateShaderResourceView(
			TangentBufferRHI,
			FRHIViewDesc::CreateBufferSRV()
				.SetType(FRHIViewDesc::EBufferType::Typed)
				.SetFormat(TangentFormat)
				.SetOffsetInBytes(Slot * Entry->TangentSlotStride * sizeof(uint32))
				.SetNumElements(Entry->NumVertices * 2)));

		UniformParameters.VertexFetch_PackedTangentsBuffer = TangentSRV;

		const TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>& UniformBuffer = Entry->UniformBuffers.Emplace_GetRef(
			TUniformBufferRef<FLocalVertexFactoryUniformShaderParameters>::CreateUniformBufferImmediate(UniformParameters, UniformBuffer_MultiFrame));

		Entry->Slots.Add({ &Geometry, UniformBuffer.GetReference() });
	}

	OutResult = ECreateResult::Created;
	return Entry;
}

FSkinningRayTracingView FSkinningRayTracingCache::GetView(int32 PrimitiveIndex, const FSkeletalMeshObject* MeshObject) const
{
	const FPrimitive* Primitive = Primitives.Find(PrimitiveIndex);

	if (!Primitive || Primitive->MeshObject != MeshObject || Primitive->SlotOffsets.IsEmpty())
	{
		return {};
	}

	const FEntry& Entry = *Entries[Primitive->EntryIndex];
	Entry.LastGatherFrame.store(GFrameNumberRenderThread, std::memory_order_relaxed);

	FSkinningRayTracingView View;
	View.Slots = MakeConstArrayView(Entry.Slots).Left(Entry.NumBuiltSlots.load(std::memory_order_acquire));
	View.InstanceIndices = Primitive->InstanceIndices;
	View.SlotOffsets = Primitive->SlotOffsets;
	View.PositionBuffer = Entry.PositionBuffer.GetReference();
	View.TangentBuffer = Entry.TangentBuffer.GetReference();
	View.LODIndex = Entry.LODIndex;
	return View;
}

void FSkinningRayTracingCache::Render(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef SkinningHeaders, FRDGBufferSRVRef BoneTransforms)
{
	using namespace UE::SkinningRayTracingCache::Private;

	const uint32 FrameNumber = GFrameNumberRenderThread;

	if (Entries.IsEmpty() || LastRenderFrame == FrameNumber)
	{
		return;
	}

	LastRenderFrame = FrameNumber;

	// The gather may run before or after this point within a frame, so a request from the previous frame also counts.
	for (TSparseArray<TUniquePtr<FEntry>>::TConstIterator It(Entries); It; ++It)
	{
		ScheduleEntries[It.GetIndex()].bActive = FrameNumber - (*It)->LastGatherFrame.load(std::memory_order_relaxed) <= 1u;
	}

	TArray<FSkinningRayTracingScheduler::FWork> Work;
	Scheduler.Schedule(ScheduleEntries, uint32(FMath::Max(GSkinningRayTracingCacheMaxTrianglesPerFrame, 0)), Work);

	if (Work.IsEmpty())
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningRayTracingCache, "SkinningRayTracingCache");

	// One dispatch per entry needs its slots contiguous in the slot list.
	Algo::StableSortBy(Work, &FSkinningRayTracingScheduler::FWork::EntryIndex);

	struct FDispatch
	{
		const FEntry* Entry = nullptr;
		uint32 PrimitiveIndex = 0;
		uint32 SlotListOffset = 0;
		uint32 NumSlots = 0;
	};

	TArray<FDispatch, FRDGArrayAllocator>& Dispatches = *GraphBuilder.AllocObject<TArray<FDispatch, FRDGArrayAllocator>>();
	TArray<uint32, FRDGArrayAllocator>& SlotList = *GraphBuilder.AllocObject<TArray<uint32, FRDGArrayAllocator>>();
	TArray<FRayTracingGeometryBuildParams, FRDGArrayAllocator>& BuildParams = *GraphBuilder.AllocObject<TArray<FRayTracingGeometryBuildParams, FRDGArrayAllocator>>();

	FSkinningRayTracingCacheSkinPassParameters* SkinPassParameters = GraphBuilder.AllocParameters<FSkinningRayTracingCacheSkinPassParameters>();
	FSkinningRayTracingCacheBuildPassParameters* BuildPassParameters = GraphBuilder.AllocParameters<FSkinningRayTracingCacheBuildPassParameters>();

	const uint64 ScratchAlignment = FMath::Max<uint64>(GRHIRayTracingScratchBufferAlignment, 1);
	const uint32 RebuildInterval = uint32(FMath::Max(GSkinningRayTracingCacheRebuildInterval, 1));
	uint64 ScratchSize = 0;

	for (const FSkinningRayTracingScheduler::FWork& Item : Work)
	{
		FEntry& Entry = *Entries[Item.EntryIndex];

		if (Dispatches.IsEmpty() || Dispatches.Last().Entry != &Entry)
		{
			// The entry's primitive list can change before the pass executes, so capture the header owner now.
			Dispatches.Add({ &Entry, uint32(Entry.Primitives[0]), uint32(SlotList.Num()), 0 });

			FRDGBufferRef PositionBuffer = GraphBuilder.RegisterExternalBuffer(Entry.PositionBuffer);
			SkinPassParameters->Outputs.Emplace(PositionBuffer, ERHIAccess::UAVCompute);
			SkinPassParameters->Outputs.Emplace(GraphBuilder.RegisterExternalBuffer(Entry.TangentBuffer), ERHIAccess::UAVCompute);
			BuildPassParameters->Inputs.Emplace(PositionBuffer, ERHIAccess::SRVCompute);
		}

		for (uint32 Slot = Item.FirstSlot; Slot < Item.FirstSlot + Item.NumSlots; ++Slot)
		{
			FSkinnedRayTracingGeometry& Geometry = *Entry.Geometries[Slot];
			const bool bRebuild = Item.bInitialBuild || Geometry.NumUpdatesSinceLastBuild >= RebuildInterval;

			FRayTracingGeometryBuildParams& Params = BuildParams.AddDefaulted_GetRef();
			Params.Geometry = Geometry.GetRHI();
			Params.BuildMode = bRebuild ? EAccelerationStructureBuildMode::Build : EAccelerationStructureBuildMode::Update;

			const FRayTracingAccelerationStructureSize& SizeInfo = Geometry.GetSizeInfo();
			ScratchSize += Align(bRebuild ? SizeInfo.BuildScratchSize : SizeInfo.UpdateScratchSize, ScratchAlignment);

			Geometry.NumUpdatesSinceLastBuild = bRebuild ? 0 : Geometry.NumUpdatesSinceLastBuild + 1;
			Geometry.LastUpdatedFrame = GFrameNumberRenderThread;
			Geometry.SetRequiresBuild(false);

			SlotList.Add(Slot);
		}

		Dispatches.Last().NumSlots += Item.NumSlots;

		if (Item.bInitialBuild)
		{
			const uint32 NumBuiltSlots = Item.FirstSlot + Item.NumSlots;
			ScheduleEntries[Item.EntryIndex].NumBuiltSlots = NumBuiltSlots;

			// Safe to expose before the passes execute: they are recorded ahead of the ray tracing scene build.
			Entry.NumBuiltSlots.store(NumBuiltSlots, std::memory_order_release);
		}
	}

	SkinPassParameters->BoneTransforms = BoneTransforms;
	SkinPassParameters->SkinningHeaders = SkinningHeaders;
	SkinPassParameters->SlotList = GraphBuilder.CreateSRV(
		CreateUploadBuffer(GraphBuilder, TEXT("SkinningRayTracingCache.SlotList"), MakeConstArrayView(SlotList), ERDGInitialDataFlags::NoCopy),
		PF_R32_UINT);

	TShaderMapRef<FSkinningRayTracingCacheCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Skin (%d slots)", SlotList.Num()),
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
			Parameters.OutPositions = Entry.PositionUAV;
			Parameters.OutTangents = Entry.TangentUAV;
			Parameters.PrimitiveIndex = Dispatch.PrimitiveIndex;
			Parameters.NumVertices = Entry.NumVertices;
			Parameters.PositionSlotStride = Entry.PositionSlotStride;
			Parameters.TangentSlotStride = Entry.TangentSlotStride;
			Parameters.WeightStride = Entry.WeightStride;
			Parameters.MaxInfluences = Entry.MaxInfluences;
			Parameters.WeightIndexSize = Entry.WeightIndexSize;
			Parameters.WeightSize = Entry.WeightSize;
			Parameters.bVariableInfluences = Entry.bVariableInfluences ? 1u : 0u;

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

	FRDGBufferDesc ScratchBufferDesc;
	ScratchBufferDesc.Usage = EBufferUsageFlags::RayTracingScratch | EBufferUsageFlags::StructuredBuffer;
	ScratchBufferDesc.BytesPerElement = uint32(ScratchAlignment);
	ScratchBufferDesc.NumElements = uint32(FMath::DivideAndRoundUp<uint64>(FMath::Max<uint64>(ScratchSize, 1), ScratchAlignment));
	BuildPassParameters->ScratchBuffer = GraphBuilder.CreateBuffer(ScratchBufferDesc, TEXT("SkinningRayTracingCache.BuildScratch"));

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

#endif // RHI_RAYTRACING
