// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanRHIPrivate.h"
#include "VulkanCommandBuffer.h"
#include "VulkanContext.h"
#include "VulkanDevice.h"
#include "VulkanGeneratedCommands.h"
#include "VulkanHeapBindings.h"
#include "VulkanPendingState.h"
#include "VulkanPipeline.h"
#include "RHICoreShader.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"


// Bounds the stream and preprocess memory of a single execute
static constexpr int32 GVulkanMaxSequencesPerExecute = 4096;

static int32 GVulkanShaderBundlesNumCPUWorkers = 4;
static FAutoConsoleVariableRef CVarVulkanShaderBundlesNumCPUWorkers(
	TEXT("r.Vulkan.ShaderBundles.NumCPUWorkers"),
	GVulkanShaderBundlesNumCPUWorkers,
	TEXT("Maximum number of threads building the sequences of native shader bundle records, including the translating thread. 0: one per task graph worker, 1: translating thread only (default: 4)."),
	ECVF_Default
);

static int32 GVulkanShaderBundlesItemsPerTask = 512;
static FAutoConsoleVariableRef CVarVulkanShaderBundlesItemsPerTask(
	TEXT("r.Vulkan.ShaderBundles.ItemsPerTask"),
	GVulkanShaderBundlesItemsPerTask,
	TEXT("Minimum number of native shader bundle records per task building their sequences (default: 512)."),
	ECVF_Default
);

static void AddMemoryBarrier(VkCommandBuffer CommandBufferHandle, VkPipelineStageFlags2 SrcStageMask, VkAccessFlags2 SrcAccessMask, VkPipelineStageFlags2 DstStageMask, VkAccessFlags2 DstAccessMask)
{
	const VkMemoryBarrier2 MemoryBarrier = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
		.pNext = nullptr,
		.srcStageMask = SrcStageMask,
		.srcAccessMask = SrcAccessMask,
		.dstStageMask = DstStageMask,
		.dstAccessMask = DstAccessMask
	};

	VkDependencyInfo DependencyInfo;
	ZeroVulkanStruct(DependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
	DependencyInfo.memoryBarrierCount = 1;
	DependencyInfo.pMemoryBarriers = &MemoryBarrier;
	VulkanRHI::vkCmdPipelineBarrier2KHR(CommandBufferHandle, &DependencyInfo);
}

// Same layout as the push data FVulkanCommandBuffer::SetBindingPushConstants records, zeroed for stages without uniform buffers
static void WriteStageBlock(uint8* OutStageBlock, const FVulkanBindingPushData* PushData)
{
	FMemory::Memzero(OutStageBlock, FVulkanGeneratedCommandsManager::StageBlockSize);
	if (PushData)
	{
		// Unlike recorded push data, a sequence can't keep the previous globals address
		check(PushData->GlobalsAddressOrFirstBinding != MAX_uint64);
		check(sizeof(uint64) + PushData->Bindings.NumBytes() <= FVulkanGeneratedCommandsManager::StageBlockSize);
		FMemory::Memcpy(OutStageBlock, &PushData->GlobalsAddressOrFirstBinding, sizeof(uint64));
		FMemory::Memcpy(OutStageBlock + sizeof(uint64), PushData->Bindings.GetData(), PushData->Bindings.NumBytes());
	}
}

// Packed globals of a record stage, allocated before the records are built
struct FRecordGlobals
{
	uint8* Data = nullptr;
	VkDeviceAddress Address = 0;
};

// Sub-allocates the packed globals of the records from a few temp block allocations, one allocation each would cost more than their copies
class FRecordGlobalsAllocator
{
public:
	FRecordGlobalsAllocator(FVulkanDevice& InDevice, FVulkanContextCommon& InContext)
		: Allocator(InDevice.GetTempBlockAllocator())
		, Context(InContext)
		, Alignment((uint32)InDevice.GetLimits().minUniformBufferOffsetAlignment)
		// Leaves room in the blocks for the other allocations
		, ChunkSize(FMath::Min<uint32>(256 * 1024, Allocator.GetBlockSize() / 4))
	{
	}

	FRecordGlobals Alloc(uint32 Size)
	{
		// The temp block allocator aligns its allocations to at least the uniform buffer offset alignment
		VulkanRHI::FVulkanAllocation Allocation;
		VkDescriptorAddressInfoEXT AddressInfo;

		if (Size > ChunkSize)
		{
			uint8* Data = Allocator.Alloc(Size, Alignment, Context, Allocation, &AddressInfo);
			return { .Data = Data, .Address = AddressInfo.address };
		}

		uint32 Offset = Align(ChunkOffset, Alignment);
		if (!ChunkData || (Offset + Size > ChunkSize))
		{
			ChunkData = Allocator.Alloc(ChunkSize, Alignment, Context, Allocation, &AddressInfo);
			ChunkAddress = AddressInfo.address;
			Offset = 0;
		}

		ChunkOffset = Offset + Size;
		return { .Data = ChunkData + Offset, .Address = ChunkAddress + Offset };
	}

private:
	VulkanRHI::FTempBlockAllocator& Allocator;
	FVulkanContextCommon& Context;
	const uint32 Alignment;
	const uint32 ChunkSize;

	uint8* ChunkData = nullptr;
	VkDeviceAddress ChunkAddress = 0;
	uint32 ChunkOffset = 0;
};

// Uniform blocks get transient descriptors from the context, the records of shaders reading them are built through the regular binding path
static bool HasUniformBlocks(const FRHIShader& Shader)
{
	const FShaderResourceTable& SRT = Shader.GetShaderResourceTable();
	const int32 NumBuffers = SRT.GetResourceTableLayoutHashes().Num();
	const TConstArrayView<uint32> UniformBlockMap = SRT.GetUniformBlockMap();
	for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
	{
		if (UniformBlockMap.IsValidIndex(BufferIndex) && (UniformBlockMap[BufferIndex] != 0))
		{
			return true;
		}
	}
	return false;
}

// Shared by the record builds of a bundle
struct FRecordBuildContext
{
	const TArray<FRHIUniformBuffer*>& StaticUniformBuffers;
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters;
#if ENABLE_RHI_VALIDATION
	// Only set when the records are built on the translating thread
	RHIValidation::FTracker* Tracker;
#endif
};

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
// Writes the stage block of a record stage with the bindings the regular binding path would resolve (static uniform buffers bound by the
// pipeline, then the shared and record parameters). The bindings belong to the building worker instead of the context's pending state, so
// that records can be built on any thread, and keep the state of the worker's previous record of the stage like the pending state does.
static void BuildRecordStageBlock(
	uint8* OutStageBlock,
	FVulkanHeapStageBindings& Bindings,
	const FRecordBuildContext& BuildContext,
	const FVulkanShader& Shader,
	const FRHIShader& ShaderRHI,
	const FRHIBatchedShaderParameters* Parameters,
	const FRecordGlobals& Globals)
{
	Bindings.SetShader(&Shader);
	Bindings.ApplyStaticUniformBuffers(ShaderRHI, BuildContext.StaticUniformBuffers);
	Bindings.SetShaderParameters({}, {}, {}, BuildContext.SharedBindlessParameters);
	if (Parameters)
	{
		Bindings.SetShaderParameters(Parameters->ParametersData, Parameters->Parameters, Parameters->ResourceParameters, Parameters->BindlessParameters);
	}

	// Records of shaders reading uniform blocks are built on the translating thread, which gives the blocks their transient descriptors
	Bindings.SetResourcesFromTables(ShaderRHI, false
#if ENABLE_RHI_VALIDATION
		, BuildContext.Tracker
#endif
	);

	const TConstArrayView<uint8> PackedGlobals = Bindings.GetPackedGlobals();
	if (!PackedGlobals.IsEmpty())
	{
		check(Globals.Data);
		FMemory::Memcpy(Globals.Data, PackedGlobals.GetData(), PackedGlobals.Num());
	}

	FVulkanBindingPushData PushData;
	const bool bHasPushData = Bindings.GetBindingPushData(Globals.Address, PushData);
	WriteStageBlock(OutStageBlock, bHasPushData ? &PushData : nullptr);
}
#endif

// Builds the records of one task, its bindings are reused from record to record
struct FRecordWorker
{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	// One per stage block of a sequence, compute records only use the first
	FVulkanHeapStageBindings StageBindings[2];
#endif
};

// Calls BuildRecord(Worker, RecordIndex) for each record index from up to r.Vulkan.ShaderBundles.NumCPUWorkers threads, the records must be independent
template<typename TBuildRecord>
static void BuildRecords(const TCHAR* DebugName, int32 NumRecords, bool bAllowParallel, const TBuildRecord& BuildRecord)
{
	int32 NumWorkers = 1;
	if (bAllowParallel && FApp::ShouldUseThreadingForPerformance() && (GVulkanShaderBundlesNumCPUWorkers != 1))
	{
		// GetNumWorkerThreads() can transiently report 0 while the scheduler restarts its workers
		NumWorkers = (GVulkanShaderBundlesNumCPUWorkers > 1) ? GVulkanShaderBundlesNumCPUWorkers : FMath::Max(FTaskGraphInterface::Get().GetNumWorkerThreads(), 1);
	}
	NumWorkers = FMath::Clamp(NumWorkers, 1, FMath::Max(NumRecords, 1));

	// The workers bound the number of tasks
	TArray<FRecordWorker, TInlineAllocator<8>> Workers;
	Workers.SetNum(NumWorkers);

	ParallelForWithExistingTaskContext(DebugName, MakeArrayView(Workers), NumRecords, FMath::Max(GVulkanShaderBundlesItemsPerTask, 1),
		[&BuildRecord](FRecordWorker& Worker, int32 RecordIndex)
		{
			FTaskTagScope Scope(ETaskTag::EParallelRhiThread);
			BuildRecord(Worker, RecordIndex);
		},
		(NumWorkers > 1) ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
}

FShaderBundleRHIRef FVulkanDynamicRHI::RHICreateShaderBundle(const FShaderBundleCreateInfo& CreateInfo)
{
	return new FRHIShaderBundle(CreateInfo);
}

void FVulkanCommandListContext::DispatchComputeShaderBundleNative(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches)
{
	FVulkanGeneratedCommandsManager& GeneratedCommands = *Device.GetGeneratedCommandsManager();
	FVulkanCommandBuffer& CommandBuffer = GetCommandBuffer();
	check(CommandBuffer.IsOutsideRenderPass());

	const FVulkanGeneratedCommandsManager::FExecutionSetKey ExecutionSetKey = { .Stages = VK_SHADER_STAGE_COMPUTE_BIT, .FragmentInterface = 0 };

	struct FNativeRecord
	{
		const FRHIShaderBundleComputeDispatch* Dispatch;
		FVulkanComputePipelineState* Pipeline;
		uint32 ExecutionSetSlot;
		bool bHasUniformBlocks;
	};
	TArray<FNativeRecord> NativeRecords;
	TArray<const FRHIShaderBundleComputeDispatch*> EmulatedRecords;
	NativeRecords.Reserve(Dispatches.Num());

	// Records of a pipeline share its execution set slot
	struct FPipelineInfo
	{
		bool bInExecutionSet;
		uint32 ExecutionSetSlot;
		bool bHasUniformBlocks;
	};
	TMap<FVulkanComputePipelineState*, FPipelineInfo> PipelineInfos;

	for (const FRHIShaderBundleComputeDispatch& Dispatch : Dispatches)
	{
		if (!Dispatch.IsValid())
		{
			continue;
		}

		// Records without an indirect bindable shader object or room in the execution set are emulated
		FVulkanComputePipelineState* Pipeline = Dispatch.RHIPipeline ? ResourceCast(Dispatch.RHIPipeline)->GetPipelineState() : nullptr;
		const FPipelineInfo* PipelineInfo = nullptr;
		if (Pipeline && Pipeline->UsesHeapBindings() && Dispatch.Shader && Dispatch.Shader->HasShaderBundleUsage())
		{
			PipelineInfo = PipelineInfos.Find(Pipeline);
			if (!PipelineInfo)
			{
				FPipelineInfo NewPipelineInfo = { .bInExecutionSet = false, .ExecutionSetSlot = 0, .bHasUniformBlocks = HasUniformBlocks(*Dispatch.Shader) };
				const FVulkanGeneratedCommandsManager::FStageShader StageShader = { .Shader = Pipeline->GetComputeShader(), .SpecializationHash = Pipeline->GetSpecializationHash() };
				NewPipelineInfo.bInExecutionSet = GeneratedCommands.FindOrAddShaders(ExecutionSetKey, MakeConstArrayView(&StageShader, 1), MakeArrayView(&NewPipelineInfo.ExecutionSetSlot, 1));
				PipelineInfo = &PipelineInfos.Add(Pipeline, NewPipelineInfo);
			}
		}

		if (PipelineInfo && PipelineInfo->bInExecutionSet)
		{
			// Like RHISetComputePipelineState
			Pipeline->FrameCounter.Set(GFrameNumberRenderThread);
			NativeRecords.Add({ .Dispatch = &Dispatch, .Pipeline = Pipeline, .ExecutionSetSlot = PipelineInfo->ExecutionSetSlot, .bHasUniformBlocks = PipelineInfo->bHasUniformBlocks });
		}
		else
		{
			EmulatedRecords.Add(&Dispatch);
		}
	}

	FVulkanBuffer* ArgBuffer = ResourceCast(RecordArgBuffer);
	constexpr uint32 SequenceStride = FVulkanGeneratedCommandsManager::ComputeSequenceStride;
	int32 NumExecutedSequences = 0;

	FRecordGlobalsAllocator GlobalsAllocator(Device, *this);
	const FRecordBuildContext BuildContext = {
		.StaticUniformBuffers = StaticUniformBuffers,
		.SharedBindlessParameters = SharedBindlessParameters,
#if ENABLE_RHI_VALIDATION
		.Tracker = Tracker
#endif
	};
#if ENABLE_RHI_VALIDATION
	// The validation tracker isn't shared between threads
	const bool bBuildInParallel = (Tracker == nullptr);
#else
	const bool bBuildInParallel = true;
#endif

	for (int32 FirstRecord = 0; FirstRecord < NativeRecords.Num(); FirstRecord += GVulkanMaxSequencesPerExecute)
	{
		const int32 NumSequences = FMath::Min(NativeRecords.Num() - FirstRecord, GVulkanMaxSequencesPerExecute);
		const TConstArrayView<FNativeRecord> Records = MakeConstArrayView(&NativeRecords[FirstRecord], NumSequences);

		VulkanRHI::FVulkanAllocation StreamAllocation;
		VkDescriptorAddressInfoEXT StreamAddressInfo;
		uint8* StreamData = Device.GetTempBlockAllocator().Alloc(NumSequences * SequenceStride, sizeof(uint32), *this, StreamAllocation, &StreamAddressInfo);

		TArray<VkBufferCopy> ArgCopies;
		ArgCopies.SetNumUninitialized(NumSequences);

		// Each record's uniform buffer push data (including a per-record copy of its packed globals) goes to its sequence instead of being recorded
		TArray<FRecordGlobals> RecordGlobals;
		RecordGlobals.SetNum(NumSequences);
		bool bAnyUniformBlocks = false;
		for (int32 SequenceIndex = 0; SequenceIndex < NumSequences; ++SequenceIndex)
		{
			const uint32 GlobalsSize = Records[SequenceIndex].Pipeline->GetShaderCodeHeader().PackedGlobalsSize;
			if (Records[SequenceIndex].bHasUniformBlocks)
			{
				bAnyUniformBlocks = true;
			}
			else if (GlobalsSize > 0)
			{
				RecordGlobals[SequenceIndex] = GlobalsAllocator.Alloc(GlobalsSize);
			}
		}

		BuildRecords(TEXT("VulkanComputeShaderBundle"), NumSequences, bBuildInParallel,
			[&Records, &RecordGlobals, &BuildContext, &ArgCopies, StreamData, ShaderBundle, ArgBuffer, StreamOffset = StreamAllocation.Offset](FRecordWorker& Worker, int32 SequenceIndex)
			{
				const FNativeRecord& Record = Records[SequenceIndex];
				const FRHIShaderBundleComputeDispatch& Dispatch = *Record.Dispatch;

				uint8* Sequence = StreamData + SequenceIndex * SequenceStride;
				FMemory::Memcpy(Sequence, &Record.ExecutionSetSlot, sizeof(uint32));

				if (!Record.bHasUniformBlocks)
				{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
					BuildRecordStageBlock(Sequence + FVulkanGeneratedCommandsManager::ComputeStageBlockOffset, Worker.StageBindings[0], BuildContext,
						*Record.Pipeline->GetComputeShader(), *Dispatch.Shader, Dispatch.Parameters.GetPtrOrNull(), RecordGlobals[SequenceIndex]);
#else
					checkNoEntry();
#endif
				}

				ArgCopies[SequenceIndex] = {
					.srcOffset = ArgBuffer->GetOffset() + ShaderBundle->ArgOffset + Dispatch.RecordIndex * ShaderBundle->ArgStride,
					.dstOffset = StreamOffset + SequenceIndex * SequenceStride + FVulkanGeneratedCommandsManager::ComputeDispatchOffset,
					.size = FVulkanGeneratedCommandsManager::ComputeSequenceStride - FVulkanGeneratedCommandsManager::ComputeDispatchOffset
				};
			});

		// The rest resolve their bindings through the regular binding path, which makes the pipelines current without binding them
		for (int32 SequenceIndex = 0; bAnyUniformBlocks && (SequenceIndex < NumSequences); ++SequenceIndex)
		{
			if (!Records[SequenceIndex].bHasUniformBlocks)
			{
				continue;
			}

			const FRHIShaderBundleComputeDispatch& Dispatch = *Records[SequenceIndex].Dispatch;

			RHISetComputePipelineState(Dispatch.RHIPipeline);
			if (SharedBindlessParameters.Num() > 0)
			{
				RHISetShaderParameters(Dispatch.Shader, {}, {}, {}, SharedBindlessParameters);
			}
			if (Dispatch.Parameters->HasParameters())
			{
				RHISetShaderParameters(Dispatch.Shader, Dispatch.Parameters->ParametersData, Dispatch.Parameters->Parameters, Dispatch.Parameters->ResourceParameters, Dispatch.Parameters->BindlessParameters);
			}
			CommitComputeResourceTables();

			FVulkanBindingPushData PushData;
			const bool bHasPushData = PendingComputeState->GetBindingPushData(*this, PushData);
			WriteStageBlock(StreamData + SequenceIndex * SequenceStride + FVulkanGeneratedCommandsManager::ComputeStageBlockOffset, bHasPushData ? &PushData : nullptr);
		}

		const VkCommandBuffer CommandBufferHandle = CommandBuffer.GetHandle();

		// The argument buffer was transitioned for indirect reads
		AddMemoryBarrier(CommandBufferHandle,
			VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_NONE,
			VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

		VulkanRHI::vkCmdCopyBuffer(CommandBufferHandle, ArgBuffer->GetHandle(), StreamAllocation.GetBufferHandle(), ArgCopies.Num(), ArgCopies.GetData());

		// Also makes the next transition of the argument buffer, which only waits for indirect reads, wait for the copy
		AddMemoryBarrier(CommandBufferHandle,
			VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
			VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_COMMAND_PREPROCESS_BIT_EXT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_COMMAND_PREPROCESS_READ_BIT_EXT);

		const bool bExecuted = GeneratedCommands.ExecuteGeneratedCommands(*this, ExecutionSetKey, ERHIShaderBundleMode::CS, StreamAddressInfo.address, NumSequences);
		CommandBuffer.InvalidateGeneratedCommandsState(VK_PIPELINE_BIND_POINT_COMPUTE);

		if (bExecuted)
		{
			NumExecutedSequences += NumSequences;
		}
		else
		{
			for (const FNativeRecord& Record : Records)
			{
				EmulatedRecords.Add(Record.Dispatch);
			}
		}
	}

	if (NativeRecords.Num() > 0)
	{
		ApplyShaderBindingLayout();
	}

	UE_LOGF(LogVulkanRHI, Verbose, "DGC compute bundle: %d sequences, %d emulated", NumExecutedSequences, EmulatedRecords.Num());

	if (EmulatedRecords.Num() > 0)
	{
		TRHICommandList_RecursiveHazardous<FVulkanCommandListContext> RHICmdList(this);
		for (const FRHIShaderBundleComputeDispatch* Dispatch : EmulatedRecords)
		{
			UE::RHICore::DispatchShaderBundleEmulation(RHICmdList, ShaderBundle, RecordArgBuffer, SharedBindlessParameters, MakeConstArrayView(Dispatch, 1));
		}
	}
}

void FVulkanCommandListContext::DispatchGraphicsShaderBundleNative(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	const FRHIShaderBundleGraphicsState& BundleState,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleGraphicsDispatch> Dispatches)
{
	FVulkanGeneratedCommandsManager& GeneratedCommands = *Device.GetGeneratedCommandsManager();
	FVulkanCommandBuffer& CommandBuffer = GetCommandBuffer();
	check(CommandBuffer.IsInsideRenderPass());

	const ERHIShaderBundleMode Mode = ShaderBundle->Mode;
	const bool bMeshShaders = (Mode == ERHIShaderBundleMode::MSPS);
	const ShaderStage::EStage MeshOrVertexStage = bMeshShaders ? ShaderStage::Mesh : ShaderStage::Vertex;
	const VkShaderStageFlags Stages = FVulkanGeneratedCommandsManager::GetModeStages(Mode);

	auto GetMeshOrVertexShader = [bMeshShaders](const FRHIShaderBundleGraphicsDispatch& Dispatch) -> FRHIGraphicsShader*
	{
		const FBoundShaderStateInput& ShaderState = Dispatch.PipelineInitializer.BoundShaderState;
		return bMeshShaders ? static_cast<FRHIGraphicsShader*>(ShaderState.GetMeshShader()) : static_cast<FRHIGraphicsShader*>(ShaderState.VertexShaderRHI);
	};

	// The generated commands don't set fixed function state, the records of a bucket share the dynamic state their pipelines set
	// (see FVulkanPendingGfxState::UpdateDynamicStates) and their fragment output interface
	struct FBucketKey
	{
		const FGfxPipelineDesc* PipelineDesc;
		uint32 FragmentInterface;

		bool operator==(const FBucketKey& Other) const
		{
			if (FragmentInterface != Other.FragmentInterface)
			{
				return false;
			}
			if (PipelineDesc == Other.PipelineDesc)
			{
				return true;
			}

			const FGfxPipelineDesc& Desc = *PipelineDesc;
			const FGfxPipelineDesc& OtherDesc = *Other.PipelineDesc;
			return (Desc.Topology == OtherDesc.Topology) && (Desc.Rasterizer == OtherDesc.Rasterizer) && (Desc.DepthStencil == OtherDesc.DepthStencil) &&
				(Desc.RasterizationSamples == OtherDesc.RasterizationSamples) && (Desc.UseAlphaToCoverage == OtherDesc.UseAlphaToCoverage) &&
				(Desc.ColorAttachmentStates == OtherDesc.ColorAttachmentStates) &&
				(Desc.VertexBindings == OtherDesc.VertexBindings) && (Desc.VertexAttributes == OtherDesc.VertexAttributes) &&
				(Desc.ShadingRate == OtherDesc.ShadingRate) && (Desc.Combiner == OtherDesc.Combiner) &&
				(Desc.RenderTargets.bHasFragmentDensityAttachment == OtherDesc.RenderTargets.bHasFragmentDensityAttachment);
		}
	};

	struct FNativeRecord
	{
		const FRHIShaderBundleGraphicsDispatch* Dispatch;
		FVulkanGraphicsPipelineState* Pipeline;
		uint32 ExecutionSetSlots[2];
		bool bHasUniformBlocks;
	};

	// Each bucket executes with the dynamic state of its first record's pipeline
	struct FBucket
	{
		FBucketKey Key;
		FRHIGraphicsPipelineState* RepresentativePipeline;
		TArray<FNativeRecord> Records;
	};

	TArray<FBucket, TInlineAllocator<4>> Buckets;
	TArray<const FRHIShaderBundleGraphicsDispatch*> EmulatedRecords;

	for (const FRHIShaderBundleGraphicsDispatch& Dispatch : Dispatches)
	{
		if (!Dispatch.IsValid())
		{
			continue;
		}

		FRHIGraphicsShader* MeshOrVertexShaderRHI = GetMeshOrVertexShader(Dispatch);
		FRHIPixelShader* PixelShaderRHI = Dispatch.PipelineInitializer.BoundShaderState.GetPixelShader();
		FVulkanGraphicsPipelineState* Pipeline = Dispatch.RHIPipeline ? ResourceCast(Dispatch.RHIPipeline)->GetPipelineState() : nullptr;
		FVulkanShader* MeshOrVertexShader = Pipeline ? Pipeline->GetStageShader(MeshOrVertexStage) : nullptr;
		FVulkanShader* PixelShader = Pipeline ? Pipeline->GetStageShader(ShaderStage::Pixel) : nullptr;

		// Execution sets only switch the bundle mode's two stages, and bind shader objects: regular pipelines (multiview) are emulated
		bool bNative = Pipeline && Pipeline->UsesHeapBindings() && Pipeline->UsesShaderObjects() &&
			MeshOrVertexShader && MeshOrVertexShaderRHI && MeshOrVertexShaderRHI->HasShaderBundleUsage() &&
			PixelShader && PixelShaderRHI && PixelShaderRHI->HasShaderBundleUsage() &&
			!Pipeline->GetStageShader(ShaderStage::Geometry) && !Pipeline->GetStageShader(ShaderStage::Task);

		FNativeRecord Record = { .Dispatch = &Dispatch, .Pipeline = Pipeline, .ExecutionSetSlots = {}, .bHasUniformBlocks = false };
		FVulkanGeneratedCommandsManager::FExecutionSetKey ExecutionSetKey = { .Stages = Stages, .FragmentInterface = 0 };
		if (bNative)
		{
			Record.bHasUniformBlocks = HasUniformBlocks(*MeshOrVertexShaderRHI) || HasUniformBlocks(*PixelShaderRHI);
			ExecutionSetKey.FragmentInterface = PixelShader->GetCodeHeader().InOutMask;

			// Slots follow ascending stage bits: vertex, then fragment, then mesh
			const FVulkanGeneratedCommandsManager::FStageShader MeshOrVertexStageShader = { .Shader = MeshOrVertexShader, .SpecializationHash = Pipeline->GetStageSpecializationHash(MeshOrVertexStage) };
			const FVulkanGeneratedCommandsManager::FStageShader PixelStageShader = { .Shader = PixelShader, .SpecializationHash = Pipeline->GetStageSpecializationHash(ShaderStage::Pixel) };
			const FVulkanGeneratedCommandsManager::FStageShader StageShaders[2] = {
				bMeshShaders ? PixelStageShader : MeshOrVertexStageShader,
				bMeshShaders ? MeshOrVertexStageShader : PixelStageShader
			};
			bNative = GeneratedCommands.FindOrAddShaders(ExecutionSetKey, StageShaders, Record.ExecutionSetSlots);
		}

		if (!bNative)
		{
			EmulatedRecords.Add(&Dispatch);
			continue;
		}

		const FBucketKey BucketKey = {
			.PipelineDesc = &Pipeline->Desc,
			.FragmentInterface = ExecutionSetKey.FragmentInterface
		};

		FBucket* Bucket = Buckets.FindByPredicate([&BucketKey](const FBucket& Candidate) { return Candidate.Key == BucketKey; });
		if (Bucket == nullptr)
		{
			Bucket = &Buckets.Add_GetRef({ .Key = BucketKey, .RepresentativePipeline = Dispatch.RHIPipeline, .Records = {} });
		}
		Bucket->Records.Add(Record);
	}

	const VkDeviceAddress ArgBufferAddress = ResourceCast(RecordArgBuffer)->GetDeviceAddress();
	constexpr uint32 SequenceStride = FVulkanGeneratedCommandsManager::GraphicsSequenceStride;
	int32 NumExecutedSequences = 0;

	FRecordGlobalsAllocator GlobalsAllocator(Device, *this);
	const FRecordBuildContext BuildContext = {
		.StaticUniformBuffers = StaticUniformBuffers,
		.SharedBindlessParameters = SharedBindlessParameters,
#if ENABLE_RHI_VALIDATION
		.Tracker = Tracker
#endif
	};
#if ENABLE_RHI_VALIDATION
	// The validation tracker isn't shared between threads
	const bool bBuildInParallel = (Tracker == nullptr);
#else
	const bool bBuildInParallel = true;
#endif

	// The VS/MS stage block is followed by the PS stage block, like in the push data
	constexpr int32 NumBlockStages = 2;
	const ShaderStage::EStage BlockStages[NumBlockStages] = { MeshOrVertexStage, ShaderStage::Pixel };

	// Same viewport as emulation
	RHISetViewport(BundleState.ViewRect.Min.X, BundleState.ViewRect.Min.Y, BundleState.DepthMin, FMath::Min(BundleState.ViewRect.Max.X, 32767), FMath::Min(BundleState.ViewRect.Max.Y, 32767), BundleState.DepthMax);

	for (const FBucket& Bucket : Buckets)
	{
		const FVulkanGeneratedCommandsManager::FExecutionSetKey ExecutionSetKey = { .Stages = Stages, .FragmentInterface = Bucket.Key.FragmentInterface };

		for (int32 FirstRecord = 0; FirstRecord < Bucket.Records.Num(); FirstRecord += GVulkanMaxSequencesPerExecute)
		{
			const int32 NumSequences = FMath::Min(Bucket.Records.Num() - FirstRecord, GVulkanMaxSequencesPerExecute);
			const TConstArrayView<FNativeRecord> Records = MakeConstArrayView(&Bucket.Records[FirstRecord], NumSequences);

			VulkanRHI::FVulkanAllocation StreamAllocation;
			VkDescriptorAddressInfoEXT StreamAddressInfo;
			uint8* StreamData = Device.GetTempBlockAllocator().Alloc(NumSequences * SequenceStride, sizeof(uint32), *this, StreamAllocation, &StreamAddressInfo);

			// Packed globals of both stages of each record
			TArray<FRecordGlobals> RecordGlobals;
			RecordGlobals.SetNum(NumSequences * NumBlockStages);
			bool bAnyUniformBlocks = false;
			for (int32 SequenceIndex = 0; SequenceIndex < NumSequences; ++SequenceIndex)
			{
				if (Records[SequenceIndex].bHasUniformBlocks)
				{
					bAnyUniformBlocks = true;
					continue;
				}

				for (int32 BlockIndex = 0; BlockIndex < NumBlockStages; ++BlockIndex)
				{
					const uint32 GlobalsSize = Records[SequenceIndex].Pipeline->GetStageShader(BlockStages[BlockIndex])->GetCodeHeader().PackedGlobalsSize;
					if (GlobalsSize > 0)
					{
						RecordGlobals[SequenceIndex * NumBlockStages + BlockIndex] = GlobalsAllocator.Alloc(GlobalsSize);
					}
				}
			}

			BuildRecords(TEXT("VulkanGraphicsShaderBundle"), NumSequences, bBuildInParallel,
				[&Records, &RecordGlobals, &BuildContext, &BlockStages, &GetMeshOrVertexShader, StreamData, ShaderBundle, ArgBufferAddress](FRecordWorker& Worker, int32 SequenceIndex)
				{
					const FNativeRecord& Record = Records[SequenceIndex];
					const FRHIShaderBundleGraphicsDispatch& Dispatch = *Record.Dispatch;

					uint8* Sequence = StreamData + SequenceIndex * SequenceStride;
					FMemory::Memcpy(Sequence, Record.ExecutionSetSlots, sizeof(FNativeRecord::ExecutionSetSlots));

					if (!Record.bHasUniformBlocks)
					{
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
						const FRHIShader* BlockShaders[NumBlockStages] = { GetMeshOrVertexShader(Dispatch), Dispatch.PipelineInitializer.BoundShaderState.GetPixelShader() };
						const FRHIBatchedShaderParameters* BlockParameters[NumBlockStages] = { Dispatch.Parameters_MSVS.GetPtrOrNull(), Dispatch.Parameters_PS.GetPtrOrNull() };
						for (int32 BlockIndex = 0; BlockIndex < NumBlockStages; ++BlockIndex)
						{
							BuildRecordStageBlock(Sequence + FVulkanGeneratedCommandsManager::GraphicsStageBlocksOffset + BlockIndex * FVulkanGeneratedCommandsManager::StageBlockSize,
								Worker.StageBindings[BlockIndex], BuildContext, *Record.Pipeline->GetStageShader(BlockStages[BlockIndex]), *BlockShaders[BlockIndex],
								BlockParameters[BlockIndex], RecordGlobals[SequenceIndex * NumBlockStages + BlockIndex]);
						}
#else
						checkNoEntry();
#endif
					}

					// Draws straight from the record argument buffer, copies aren't allowed inside a render pass
					const VkDrawIndirectCountIndirectCommandEXT DrawCount = {
						.bufferAddress = ArgBufferAddress + ShaderBundle->ArgOffset + Dispatch.RecordIndex * ShaderBundle->ArgStride,
						.stride = ShaderBundle->ArgStride,
						.commandCount = 1
					};
					FMemory::Memcpy(Sequence + FVulkanGeneratedCommandsManager::GraphicsDrawOffset, &DrawCount, sizeof(DrawCount));
				});

			// The rest resolve their bindings through the regular binding path, which makes the pipelines current without binding them
			for (int32 SequenceIndex = 0; bAnyUniformBlocks && (SequenceIndex < NumSequences); ++SequenceIndex)
			{
				if (!Records[SequenceIndex].bHasUniformBlocks)
				{
					continue;
				}

				const FRHIShaderBundleGraphicsDispatch& Dispatch = *Records[SequenceIndex].Dispatch;
				FRHIGraphicsShader* MeshOrVertexShaderRHI = GetMeshOrVertexShader(Dispatch);
				FRHIPixelShader* PixelShaderRHI = Dispatch.PipelineInitializer.BoundShaderState.GetPixelShader();
				FVulkanGraphicsPipelineState* Pipeline = Records[SequenceIndex].Pipeline;

				PendingGfxState->SetGfxPipeline(Pipeline, false);
				ApplyGraphicsStaticUniformBuffers(Pipeline);
				if (SharedBindlessParameters.Num() > 0)
				{
					RHISetShaderParameters(MeshOrVertexShaderRHI, {}, {}, {}, SharedBindlessParameters);
					RHISetShaderParameters(PixelShaderRHI, {}, {}, {}, SharedBindlessParameters);
				}
				if (Dispatch.Parameters_MSVS->HasParameters())
				{
					RHISetShaderParameters(MeshOrVertexShaderRHI, Dispatch.Parameters_MSVS->ParametersData, Dispatch.Parameters_MSVS->Parameters, Dispatch.Parameters_MSVS->ResourceParameters, Dispatch.Parameters_MSVS->BindlessParameters);
				}
				if (Dispatch.Parameters_PS->HasParameters())
				{
					RHISetShaderParameters(PixelShaderRHI, Dispatch.Parameters_PS->ParametersData, Dispatch.Parameters_PS->Parameters, Dispatch.Parameters_PS->ResourceParameters, Dispatch.Parameters_PS->BindlessParameters);
				}
				CommitGraphicsResourceTables();

				uint8* Sequence = StreamData + SequenceIndex * SequenceStride;
				for (int32 BlockIndex = 0; BlockIndex < NumBlockStages; ++BlockIndex)
				{
					FVulkanBindingPushData PushData;
					const bool bHasPushData = PendingGfxState->GetBindingPushData(*this, BlockStages[BlockIndex], PushData);
					WriteStageBlock(Sequence + FVulkanGeneratedCommandsManager::GraphicsStageBlocksOffset + BlockIndex * FVulkanGeneratedCommandsManager::StageBlockSize, bHasPushData ? &PushData : nullptr);
				}
			}

			// The representative pipeline sets the dynamic state, the execution set's initial shaders replace its shaders
			CommandBuffer.bHasPipeline = false;
			RHISetGraphicsPipelineState(Bucket.RepresentativePipeline, BundleState.StencilRef, false);
			PendingGfxState->UpdateDynamicStates(CommandBuffer);
			const bool bExecuted = GeneratedCommands.ExecuteGeneratedCommands(*this, ExecutionSetKey, Mode, StreamAddressInfo.address, NumSequences);
			CommandBuffer.InvalidateGeneratedCommandsState(VK_PIPELINE_BIND_POINT_GRAPHICS);

			if (bExecuted)
			{
				NumExecutedSequences += NumSequences;
			}
			else
			{
				for (const FNativeRecord& Record : Records)
				{
					EmulatedRecords.Add(Record.Dispatch);
				}
			}
		}
	}

	if (Buckets.Num() > 0)
	{
		ApplyShaderBindingLayout();
	}

	UE_LOGF(LogVulkanRHI, Verbose, "DGC graphics bundle: %d sequences in %d buckets, %d emulated", NumExecutedSequences, Buckets.Num(), EmulatedRecords.Num());

	if (EmulatedRecords.Num() > 0)
	{
		TRHICommandList_RecursiveHazardous<FVulkanCommandListContext> RHICmdList(this);
		for (const FRHIShaderBundleGraphicsDispatch* Dispatch : EmulatedRecords)
		{
			UE::RHICore::DispatchShaderBundleEmulation(RHICmdList, ShaderBundle, RecordArgBuffer, BundleState, SharedBindlessParameters, MakeConstArrayView(Dispatch, 1));
		}
	}
}

void FVulkanCommandListContext::RHIDispatchComputeShaderBundle(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleComputeDispatch> Dispatches,
	ERHIShaderBundleMethod Method)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RHIDispatchShaderBundle);
	check(ShaderBundle != nullptr && Dispatches.Num() > 0);

	FVulkanGeneratedCommandsManager* GeneratedCommands = Device.GetGeneratedCommandsManager();
	if ((Method == ERHIShaderBundleMethod::Native) && GeneratedCommands && GeneratedCommands->SupportsMode(ShaderBundle->Mode))
	{
		FlushPendingDescriptorUpdates();
		DispatchComputeShaderBundleNative(ShaderBundle, RecordArgBuffer, SharedBindlessParameters, Dispatches);
	}
	else
	{
		TRHICommandList_RecursiveHazardous<FVulkanCommandListContext> RHICmdList(this);
		UE::RHICore::DispatchShaderBundleEmulation(RHICmdList, ShaderBundle, RecordArgBuffer, SharedBindlessParameters, Dispatches);
	}
}

void FVulkanCommandListContext::RHIDispatchGraphicsShaderBundle(
	FRHIShaderBundle* ShaderBundle,
	FRHIBuffer* RecordArgBuffer,
	const FRHIShaderBundleGraphicsState& BundleState,
	TConstArrayView<FRHIShaderParameterResource> SharedBindlessParameters,
	TConstArrayView<FRHIShaderBundleGraphicsDispatch> Dispatches,
	ERHIShaderBundleMethod Method)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RHIDispatchShaderBundle);
	check(ShaderBundle != nullptr && Dispatches.Num() > 0);

	FVulkanGeneratedCommandsManager* GeneratedCommands = Device.GetGeneratedCommandsManager();
	if ((Method == ERHIShaderBundleMethod::Native) && GeneratedCommands && GeneratedCommands->SupportsMode(ShaderBundle->Mode))
	{
		DispatchGraphicsShaderBundleNative(ShaderBundle, RecordArgBuffer, BundleState, SharedBindlessParameters, Dispatches);
	}
	else
	{
		TRHICommandList_RecursiveHazardous<FVulkanCommandListContext> RHICmdList(this);
		UE::RHICore::DispatchShaderBundleEmulation(RHICmdList, ShaderBundle, RecordArgBuffer, BundleState, SharedBindlessParameters, Dispatches);
	}
}
