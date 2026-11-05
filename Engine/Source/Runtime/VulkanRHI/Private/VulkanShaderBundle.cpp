// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanRHIPrivate.h"
#include "VulkanCommandBuffer.h"
#include "VulkanContext.h"
#include "VulkanDevice.h"
#include "VulkanGeneratedCommands.h"
#include "VulkanPendingState.h"
#include "VulkanPipeline.h"
#include "RHICoreShader.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"


// Bounds the stream and preprocess memory of a single execute
static constexpr int32 GVulkanMaxSequencesPerExecute = 4096;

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
		uint32 ExecutionSetSlot;
	};
	TArray<FNativeRecord> NativeRecords;
	TArray<const FRHIShaderBundleComputeDispatch*> EmulatedRecords;
	NativeRecords.Reserve(Dispatches.Num());

	for (const FRHIShaderBundleComputeDispatch& Dispatch : Dispatches)
	{
		if (!Dispatch.IsValid())
		{
			continue;
		}

		// Records without an indirect bindable shader object or room in the execution set are emulated
		FVulkanComputePipelineState* Pipeline = Dispatch.RHIPipeline ? ResourceCast(Dispatch.RHIPipeline)->GetPipelineState() : nullptr;
		FNativeRecord Record = { .Dispatch = &Dispatch, .ExecutionSetSlot = 0 };
		bool bNative = Pipeline && Pipeline->UsesBindless() && Dispatch.Shader && Dispatch.Shader->HasShaderBundleUsage();
		if (bNative)
		{
			const FVulkanGeneratedCommandsManager::FStageShader StageShader = { .Shader = Pipeline->GetComputeShader(), .SpecializationHash = Pipeline->GetSpecializationHash() };
			bNative = GeneratedCommands.FindOrAddShaders(ExecutionSetKey, MakeConstArrayView(&StageShader, 1), MakeArrayView(&Record.ExecutionSetSlot, 1));
		}

		if (bNative)
		{
			NativeRecords.Add(Record);
		}
		else
		{
			EmulatedRecords.Add(&Dispatch);
		}
	}

	FVulkanBuffer* ArgBuffer = ResourceCast(RecordArgBuffer);
	constexpr uint32 SequenceStride = FVulkanGeneratedCommandsManager::ComputeSequenceStride;
	int32 NumExecutedSequences = 0;

	for (int32 FirstRecord = 0; FirstRecord < NativeRecords.Num(); FirstRecord += GVulkanMaxSequencesPerExecute)
	{
		const int32 NumSequences = FMath::Min(NativeRecords.Num() - FirstRecord, GVulkanMaxSequencesPerExecute);
		const TConstArrayView<FNativeRecord> Records = MakeConstArrayView(&NativeRecords[FirstRecord], NumSequences);

		VulkanRHI::FVulkanAllocation StreamAllocation;
		VkDescriptorAddressInfoEXT StreamAddressInfo;
		uint8* StreamData = Device.GetTempBlockAllocator().Alloc(NumSequences * SequenceStride, sizeof(uint32), *this, StreamAllocation, &StreamAddressInfo);

		TArray<VkBufferCopy> ArgCopies;
		ArgCopies.SetNumUninitialized(NumSequences);

		// Each record resolves its bindings through the regular binding path, its uniform buffer push data (including a per-record
		// copy of its global constant buffer) goes to its sequence instead of being recorded
		for (int32 SequenceIndex = 0; SequenceIndex < NumSequences; ++SequenceIndex)
		{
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

			uint8* Sequence = StreamData + SequenceIndex * SequenceStride;
			FMemory::Memcpy(Sequence, &Records[SequenceIndex].ExecutionSetSlot, sizeof(uint32));

			FVulkanBindingPushData PushData;
			const bool bHasPushData = PendingComputeState->GetBindingPushData(*this, PushData);
			WriteStageBlock(Sequence + FVulkanGeneratedCommandsManager::ComputeStageBlockOffset, bHasPushData ? &PushData : nullptr);

			ArgCopies[SequenceIndex] = {
				.srcOffset = ArgBuffer->GetOffset() + ShaderBundle->ArgOffset + Dispatch.RecordIndex * ShaderBundle->ArgStride,
				.dstOffset = StreamAllocation.Offset + SequenceIndex * SequenceStride + FVulkanGeneratedCommandsManager::ComputeDispatchOffset,
				.size = FVulkanGeneratedCommandsManager::ComputeSequenceStride - FVulkanGeneratedCommandsManager::ComputeDispatchOffset
			};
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
		uint32 ExecutionSetSlots[2];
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

		// Execution sets only switch the bundle mode's two stages
		bool bNative = Pipeline && Pipeline->UsesBindless() &&
			MeshOrVertexShader && MeshOrVertexShaderRHI && MeshOrVertexShaderRHI->HasShaderBundleUsage() &&
			PixelShader && PixelShaderRHI && PixelShaderRHI->HasShaderBundleUsage() &&
			!Pipeline->GetStageShader(ShaderStage::Geometry) && !Pipeline->GetStageShader(ShaderStage::Task);

		FNativeRecord Record = { .Dispatch = &Dispatch, .ExecutionSetSlots = {} };
		FVulkanGeneratedCommandsManager::FExecutionSetKey ExecutionSetKey = { .Stages = Stages, .FragmentInterface = 0 };
		if (bNative)
		{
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

			// Same as compute bundles, the pipelines are made current for their bindings without being bound
			for (int32 SequenceIndex = 0; SequenceIndex < NumSequences; ++SequenceIndex)
			{
				const FRHIShaderBundleGraphicsDispatch& Dispatch = *Records[SequenceIndex].Dispatch;
				FRHIGraphicsShader* MeshOrVertexShaderRHI = GetMeshOrVertexShader(Dispatch);
				FRHIPixelShader* PixelShaderRHI = Dispatch.PipelineInitializer.BoundShaderState.GetPixelShader();
				FVulkanGraphicsPipelineState* Pipeline = ResourceCast(Dispatch.RHIPipeline)->GetPipelineState();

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
				FMemory::Memcpy(Sequence, Records[SequenceIndex].ExecutionSetSlots, sizeof(FNativeRecord::ExecutionSetSlots));

				// The VS/MS stage block is followed by the PS stage block, like in the push data
				const ShaderStage::EStage BlockStages[2] = { MeshOrVertexStage, ShaderStage::Pixel };
				for (int32 BlockIndex = 0; BlockIndex < UE_ARRAY_COUNT(BlockStages); ++BlockIndex)
				{
					FVulkanBindingPushData PushData;
					const bool bHasPushData = PendingGfxState->GetBindingPushData(*this, BlockStages[BlockIndex], PushData);
					WriteStageBlock(Sequence + FVulkanGeneratedCommandsManager::GraphicsStageBlocksOffset + BlockIndex * FVulkanGeneratedCommandsManager::StageBlockSize, bHasPushData ? &PushData : nullptr);
				}

				// Draws straight from the record argument buffer, copies aren't allowed inside a render pass
				const VkDrawIndirectCountIndirectCommandEXT DrawCount = {
					.bufferAddress = ArgBufferAddress + ShaderBundle->ArgOffset + Dispatch.RecordIndex * ShaderBundle->ArgStride,
					.stride = ShaderBundle->ArgStride,
					.commandCount = 1
				};
				FMemory::Memcpy(Sequence + FVulkanGeneratedCommandsManager::GraphicsDrawOffset, &DrawCount, sizeof(DrawCount));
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
