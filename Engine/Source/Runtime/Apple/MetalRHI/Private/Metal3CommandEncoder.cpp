// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Metal3CommandEncoder.cpp: Metal 3 Command Encoder Implementation.
=============================================================================*/

#include "Metal3CommandEncoder.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalRHIContext.h"
#include "MetalCommandBuffer.h"
#include "MetalCommandQueue.h"
#include "MetalDevice.h"
#include "MetalProfiler.h"

FMetal3CommandEncoder::FMetal3CommandEncoder(FMetalDevice& MetalDevice, FMetal3CommandQueue& InCommandQueue)
	: FMetalEncoderCommon(MetalDevice)
	, CommandQueue(InCommandQueue)
{
}

void FMetal3CommandEncoder::Release(void)
{
	check(!IsRenderCommandEncoderActive());
	check(!IsComputeCommandEncoderActive());
	check(!IsBlitCommandEncoderActive());
#if METAL_RHI_RAYTRACING
	check(!IsAccelerationStructureCommandEncoderActive());
#endif
	ReleaseDebugGroups();
	ReleaseShaderBuffers();
}

void FMetal3CommandEncoder::Reset(void)
{
	check(!IsRenderCommandEncoderActive());
	check(!IsComputeCommandEncoderActive());
	check(!IsBlitCommandEncoderActive());
#if METAL_RHI_RAYTRACING
	check(!IsAccelerationStructureCommandEncoderActive());
#endif
	RenderPassDesc = nullptr;
	ResetStoreActions();
	ResetShaderBuffers();
	ReleaseDebugGroups();
}

void FMetal3CommandEncoder::ResetLive(void)
{
	for (uint32 Frequency = 0; Frequency < uint32(MTL::FunctionTypeObject)+1; Frequency++)
	{
		for (uint32 i = 0; i < ML_MaxBuffers; i++)
		{
			ShaderBuffers[Frequency].Buffers[i] = nullptr;
		}
		ShaderBuffers[Frequency].ResetReferencedResources();
		FMemory::Memzero(ShaderBuffers[Frequency].Bytes);
		FMemory::Memzero(ShaderBuffers[Frequency].Offsets);
		ShaderBuffers[Frequency].ResetExtraData();
		ShaderBuffers[Frequency].Bound = 0;
	}

	if (IsRenderCommandEncoderActive())
	{
		for (uint32 i = 0; i < ML_MaxBuffers; i++)
		{
			RenderCommandEncoder->setVertexBuffer(nullptr, 0, i);
			RenderCommandEncoder->setFragmentBuffer(nullptr, 0, i);
		}

		for (uint32 i = 0; i < ML_MaxTextures; i++)
		{
			RenderCommandEncoder->setVertexTexture(nullptr, i);
			RenderCommandEncoder->setFragmentTexture(nullptr, i);
		}
	}
	else if (IsComputeCommandEncoderActive())
	{
		for (uint32 i = 0; i < ML_MaxBuffers; i++)
		{
			ComputeCommandEncoder->setBuffer(nullptr, 0, i);
		}

		for (uint32 i = 0; i < ML_MaxTextures; i++)
		{
			ComputeCommandEncoder->setTexture(nullptr, i);
		}
	}
}

void FMetal3CommandEncoder::StartCommandBuffer(void)
{
	check(!CommandBuffer || EncoderNum == 0);
	check(IsRenderCommandEncoderActive() == false
          && IsComputeCommandEncoderActive() == false
          && IsBlitCommandEncoderActive() == false
#if METAL_RHI_RAYTRACING
		  && IsAccelerationStructureCommandEncoderActive() == false
#endif // METAL_RHI_RAYTRACING
		  );

	if (!CommandBuffer)
	{
		CommandBuffer = CommandQueue.CreateCommandBuffer();

		if (DebugGroups.Num())
		{
			CommandBuffer->GetMTLCmdBuffer()->setLabel(DebugGroups.Last());
		}
	}
}

void FMetal3CommandEncoder::EndCommandBuffer(IRHICommandContext* Context)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	check(CommandBuffer);
	check(IsRenderCommandEncoderActive() == false
		  && IsComputeCommandEncoderActive() == false
		  && IsBlitCommandEncoderActive() == false
#if METAL_RHI_RAYTRACING
		  && IsAccelerationStructureCommandEncoderActive() == false
#endif // METAL_RHI_RAYTRACING
		  );

	if(CommandBuffer->GetMTLCmdBuffer()->label() == nullptr && DebugGroups.Num() > 0)
	{
		CommandBuffer->GetMTLCmdBuffer()->setLabel(DebugGroups.Last());
	}

	RingBuffer.Commit(CommandBuffer);

#if METAL_DEBUG_OPTIONS
	if(Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelValidation)
	{
		for (FMetalBufferPtr Buffer : ActiveBuffers)
		{
			Device.AddActiveBuffer(Buffer->GetMTLBuffer(), Buffer->GetRange());
		}

		TSet<FMetalBufferPtr> NewActiveBuffers = MoveTemp(ActiveBuffers);

		auto* MetalContext = static_cast<FMetalRHICommandContext*>(Context);
		MetalContext->GetContextSyncPoint()->OnCompletionCallback([&InDevice = Device, NewActiveBuffers]()
		{
			for (FMetalBufferPtr Buffer : NewActiveBuffers)
			{
				InDevice.RemoveActiveBuffer(Buffer->GetMTLBuffer(), Buffer->GetRange());
			}
		});
	}
#endif

	CommandBuffer = nullptr;
	EncoderNum = 0;
}

#if METAL_RHI_RAYTRACING
bool FMetal3CommandEncoder::IsAccelerationStructureCommandEncoderActive(void) const
{
	return AccelerationStructureCommandEncoder.get() != nullptr;
}
#endif // METAL_RHI_RAYTRACING

MTL::RenderCommandEncoder* FMetal3CommandEncoder::GetRenderCommandEncoder(void)
{
	check(IsRenderCommandEncoderActive() && RenderCommandEncoder);
	return RenderCommandEncoder.get();
}

MTL::ComputeCommandEncoder* FMetal3CommandEncoder::GetComputeCommandEncoder(void)
{
	check(IsComputeCommandEncoderActive());
	return ComputeCommandEncoder.get();
}

MTL::BlitCommandEncoder* FMetal3CommandEncoder::GetBlitCommandEncoder(void)
{
	check(IsBlitCommandEncoderActive());
	return BlitCommandEncoder.get();
}

#if METAL_RHI_RAYTRACING
MTL::AccelerationStructureCommandEncoder* FMetal3CommandEncoder::GetAccelerationStructureCommandEncoder(void)
{
	check(IsAccelerationStructureCommandEncoderActive());
	return AccelerationStructureCommandEncoder.get();
}
#endif // METAL_RHI_RAYTRACING

FMetalCounterSampler* FMetal3CommandEncoder::GetStageSampler() const
{
	return Device.SupportsFeature(EMetalFeaturesStageCounterSampling) ? Device.GetCounterSampler() : nullptr;
}

MTLParallelRenderCommandEncoderPtr FMetal3CommandEncoder::BeginParallelRenderCommandEncoding()
{
	return BeginParallelRenderCommandEncoding(GetStageSampler());
}

void FMetal3CommandEncoder::BeginRenderCommandEncoding()
{
	BeginRenderCommandEncoding(GetStageSampler());
}

void FMetal3CommandEncoder::BeginComputeCommandEncoding(MTL::DispatchType Type)
{
	BeginComputeCommandEncoding(Type, GetStageSampler());
}

void FMetal3CommandEncoder::BeginBlitCommandEncoding()
{
	BeginBlitCommandEncoding(GetStageSampler());
}

void FMetal3CommandEncoder::BeginRenderCommandEncoding(FMetalCounterSampler* Sampler)
{
	check(RenderPassDesc);
	check(CommandBuffer);
	check(!IsAnyCommandEncoderActive());

    // Clear Residency Cache (TODO: Move this to a separate function)
    ResourceUsage.Empty();

	if(Sampler)
	{
		CommandBuffer->AddCounterSample(Sampler->SetupStageCounters(RenderPassDesc));
	}

    RenderCommandEncoder = NS::RetainPtr(CommandBuffer->GetMTLCmdBuffer()->renderCommandEncoder(RenderPassDesc));
	EncoderNum++;

	METAL_TRACE_BEGIN_ENCODER(CommandBuffer, Render, DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("RenderPass"));

	if(GetEmitDrawEvents())
	{
		NS::String* Label = FStringToNSString(FString::Printf(TEXT("RenderEncoder: %s"), DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("InitialPass")));
		RenderCommandEncoder->setLabel(Label);

        for (NS::String* Group : DebugGroups)
        {
            RenderCommandEncoder->pushDebugGroup(Group);
        }
	}
}

void FMetal3CommandEncoder::BeginRenderCommandEncoding(MTL::RenderPassDescriptor* InRenderPassDesc, MTLParallelRenderCommandEncoderPtr ParallelEncoder)
{
	ResourceUsage.Empty();

	RenderPassDesc = InRenderPassDesc;
	RenderCommandEncoder = NS::RetainPtr(ParallelEncoder->renderCommandEncoder());
	bIsParallelEncoding = true;

	EncoderNum++;

	METAL_TRACE_BEGIN_ENCODER(CommandBuffer, Render, DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("ParallelRenderChild"));

	if(GetEmitDrawEvents())
	{
		NS::String* Label = FStringToNSString(FString::Printf(TEXT("RenderEncoder: %s"), DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("InitialPass")));
		RenderCommandEncoder->setLabel(Label);

		for (NS::String* Group : DebugGroups)
		{
			RenderCommandEncoder->pushDebugGroup(Group);
		}
	}
}

MTLParallelRenderCommandEncoderPtr FMetal3CommandEncoder::BeginParallelRenderCommandEncoding(FMetalCounterSampler* Sampler)
{
	check(RenderPassDesc);
	check(CommandBuffer);
	check(!IsAnyCommandEncoderActive());

	// Clear Residency Cache (TODO: Move this to a separate function)
	ResourceUsage.Empty();

	if(Sampler)
	{
		CommandBuffer->AddCounterSample(Sampler->SetupStageCounters(RenderPassDesc));
	}

	ParallelRenderCommandEncoder = NS::RetainPtr(CommandBuffer->GetMTLCmdBuffer()->parallelRenderCommandEncoder(RenderPassDesc));
	EncoderNum++;

	METAL_TRACE_BEGIN_ENCODER(CommandBuffer, ParallelRender, DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("ParallelRenderPass"));

	return ParallelRenderCommandEncoder;
}

void FMetal3CommandEncoder::BeginComputeCommandEncoding(MTL::DispatchType DispatchType, FMetalCounterSampler* Sampler)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	check(CommandBuffer);

	// Clear Residency Cache (TODO: Move this to a separate function)
    ResourceUsage.Empty();

	MTL::ComputePassDescriptor* ComputePassDesc = MTL::ComputePassDescriptor::alloc()->init();
	ComputePassDesc->setDispatchType(DispatchType);

	if(Sampler)
	{
		CommandBuffer->AddCounterSample(Sampler->SetupStageCounters(ComputePassDesc));
	}

	ComputeCommandEncoder = NS::RetainPtr(CommandBuffer->GetMTLCmdBuffer()->computeCommandEncoder(ComputePassDesc));

	ComputePassDesc->release();

	EncoderNum++;

	METAL_TRACE_BEGIN_ENCODER(CommandBuffer, Compute, DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("Compute"));

	if(GetEmitDrawEvents())
	{
        NS::String* Label = FStringToNSString(FString::Printf(TEXT("ComputeEncoder: %s"), DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("InitialPass")));
        ComputeCommandEncoder->setLabel(Label);

        for (NS::String* Group : DebugGroups)
        {
            ComputeCommandEncoder->pushDebugGroup(Group);
        }
	}
}

void FMetal3CommandEncoder::BeginBlitCommandEncoding(FMetalCounterSampler* Sampler)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	check(CommandBuffer);
	check(!IsAnyCommandEncoderActive());

	MTL::BlitPassDescriptor* BlitPassDesc = MTL::BlitPassDescriptor::alloc()->init();

	if(Sampler)
	{
		CommandBuffer->AddCounterSample(Sampler->SetupStageCounters(BlitPassDesc));
	}

    BlitCommandEncoder = NS::RetainPtr(CommandBuffer->GetMTLCmdBuffer()->blitCommandEncoder(BlitPassDesc));

	BlitPassDesc->release();

	EncoderNum++;

	METAL_TRACE_BEGIN_ENCODER(CommandBuffer, Blit, DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("Blit"));

	if(GetEmitDrawEvents())
	{
        NS::String* Label = FStringToNSString(FString::Printf(TEXT("BlitEncoder: %s"), DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("InitialPass")));
		BlitCommandEncoder->setLabel(Label);

        for (NS::String* Group : DebugGroups)
        {
            BlitCommandEncoder->pushDebugGroup(Group);
        }
	}
}

#if METAL_RHI_RAYTRACING
void FMetal3CommandEncoder::BeginAccelerationStructureCommandEncoding(void)
{
	check(CommandBuffer);
	check(!IsAnyCommandEncoderActive());

	EncoderNum++;

	METAL_TRACE_BEGIN_ENCODER(CommandBuffer, AccelerationStructure, DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("AccelerationStructure"));

	AccelerationStructureCommandEncoder = NS::RetainPtr(CommandBuffer->GetMTLCmdBuffer()->accelerationStructureCommandEncoder());

	if(GetEmitDrawEvents())
	{
		NS::String* Label = FStringToNSString(FString::Printf(TEXT("AccelerationStructureEncoder: %s"), DebugGroups.Num() > 0 ? *NSStringToFString(DebugGroups.Last()) : TEXT("InitialPass")));
		AccelerationStructureCommandEncoder->setLabel(Label);

		for (NS::String* Group : DebugGroups)
		{
			AccelerationStructureCommandEncoder->pushDebugGroup(Group);
		}
	}
}
#endif // METAL_RHI_RAYTRACING

void FMetal3CommandEncoder::EndEncoding()
{
    MTL_SCOPED_AUTORELEASE_POOL;

    if(IsRenderCommandEncoderActive())
    {
        if (RenderCommandEncoder)
        {
            check(RenderPassDesc);

			if(!bIsParallelEncoding)
			{
				MTL::RenderPassColorAttachmentDescriptorArray* ColorAttachments = RenderPassDesc->colorAttachments();
				for (uint32 i = 0; i < MaxSimultaneousRenderTargets; i++)
				{
					MTL::RenderPassColorAttachmentDescriptor* ColorAttachment = ColorAttachments->object(i);
					if (ColorAttachment->texture() && ColorAttachment->storeAction() == MTL::StoreActionUnknown)
					{
						MTL::StoreAction Action = ColorStoreActions[i];
						check(Action != MTL::StoreActionUnknown);
						RenderCommandEncoder->setColorStoreAction((MTL::StoreAction)Action, i);
					}
				}

				if (RenderPassDesc->depthAttachment()->texture() &&
					RenderPassDesc->depthAttachment()->storeAction() == MTL::StoreActionUnknown)
				{
					MTL::StoreAction Action = DepthStoreAction;
					check(Action != MTL::StoreActionUnknown);
					RenderCommandEncoder->setDepthStoreAction((MTL::StoreAction)Action);
				}
				if (RenderPassDesc->stencilAttachment()->texture() &&
					RenderPassDesc->stencilAttachment()->storeAction() == MTL::StoreActionUnknown)
				{
					MTL::StoreAction Action = StencilStoreAction;
					check(Action != MTL::StoreActionUnknown);
					RenderCommandEncoder->setStencilStoreAction((MTL::StoreAction)Action);
				}
			}
			else
			{
				check(!CommandBuffer);
			}

            RenderCommandEncoder->endEncoding();
            RenderCommandEncoder.reset();
			bIsParallelEncoding = false;
        }
    }
	else if(IsParallelRenderCommandEncoderActive())
	{
		if (ParallelRenderCommandEncoder)
		{
			check(RenderPassDesc);

			MTL::RenderPassColorAttachmentDescriptorArray* ColorAttachments = RenderPassDesc->colorAttachments();
			for (uint32 i = 0; i < MaxSimultaneousRenderTargets; i++)
			{
				MTL::RenderPassColorAttachmentDescriptor* ColorAttachment = ColorAttachments->object(i);
				if (ColorAttachment->texture() && ColorAttachment->storeAction() == MTL::StoreActionUnknown)
				{
					MTL::StoreAction Action = ColorStoreActions[i];
					check(Action != MTL::StoreActionUnknown);
					ParallelRenderCommandEncoder->setColorStoreAction((MTL::StoreAction)Action, i);
				}
			}

			if (RenderPassDesc->depthAttachment()->texture() &&
				RenderPassDesc->depthAttachment()->storeAction() == MTL::StoreActionUnknown)
			{
				MTL::StoreAction Action = DepthStoreAction;
				check(Action != MTL::StoreActionUnknown);
				ParallelRenderCommandEncoder->setDepthStoreAction((MTL::StoreAction)Action);
			}
			if (RenderPassDesc->stencilAttachment()->texture() &&
				RenderPassDesc->stencilAttachment()->storeAction() == MTL::StoreActionUnknown)
			{
				MTL::StoreAction Action = StencilStoreAction;
				check(Action != MTL::StoreActionUnknown);
				ParallelRenderCommandEncoder->setStencilStoreAction((MTL::StoreAction)Action);
			}

			ParallelRenderCommandEncoder->endEncoding();
			ParallelRenderCommandEncoder.reset();
		}
	}
    else if(IsComputeCommandEncoderActive())
    {
        ComputeCommandEncoder->endEncoding();
        ComputeCommandEncoder.reset();
    }
    else if(IsBlitCommandEncoderActive())
    {
        BlitCommandEncoder->endEncoding();
        BlitCommandEncoder.reset();
    }
#if METAL_RHI_RAYTRACING
    else if(IsAccelerationStructureCommandEncoderActive())
    {
        AccelerationStructureCommandEncoder->endEncoding();
        AccelerationStructureCommandEncoder.reset();
    }
#endif // METAL_RHI_RAYTRACING

	ClearShaderBuffersAfterEncoding();

	METAL_TRACE_END_ENCODER(CommandBuffer);
}

void FMetal3CommandEncoder::SignalEvent(MTLEventPtr Event, uint32_t SignalCount)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SignalEvent);
	check(CommandBuffer);

	if(IsAnyCommandEncoderActive())
	{
		EndEncoding();
	}
	CommandBuffer->GetMTLCmdBuffer()->encodeSignalEvent(Event.get(), SignalCount);
}

void FMetal3CommandEncoder::WaitForEvent(MTLEventPtr Event, uint32_t SignalCount)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, WaitForEvent);
	check(!IsAnyCommandEncoderActive());
	check(CommandBuffer);

	CommandBuffer->GetMTLCmdBuffer()->encodeWait(Event.get(), SignalCount);
}

void FMetal3CommandEncoder::SignalSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SignalSharedEvent);
	check(CommandBuffer);

	if(IsAnyCommandEncoderActive())
	{
		EndEncoding();
	}
	CommandBuffer->GetMTLCmdBuffer()->encodeSignalEvent(Event.get(), SignalCount);
}

void FMetal3CommandEncoder::WaitForSharedEvent(MTLSharedEventPtr Event, uint32_t SignalCount)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, WaitForSharedEvent);
	check(!IsAnyCommandEncoderActive());
	check(CommandBuffer);

	CommandBuffer->GetMTLCmdBuffer()->encodeWait(Event.get(), SignalCount);
}

void FMetal3CommandEncoder::InsertDebugSignpost(NS::String* String)
{
	METAL_TRACE_DEBUG_GROUP(CommandBuffer, InsertDebugSignpost, String ? String->utf8String() : "");
	if (String)
	{
		if (RenderCommandEncoder)
		{
			RenderCommandEncoder->insertDebugSignpost(String);
		}
		else if (ComputeCommandEncoder)
		{
			ComputeCommandEncoder->insertDebugSignpost(String);
		}
		else if (BlitCommandEncoder)
		{
			BlitCommandEncoder->insertDebugSignpost(String);
		}
#if METAL_RHI_RAYTRACING
		else if (AccelerationStructureCommandEncoder)
		{
			AccelerationStructureCommandEncoder->insertDebugSignpost(String);
		}
#endif // METAL_RHI_RAYTRACING
	}
}

void FMetal3CommandEncoder::PushDebugGroup(NS::String* String)
{
	METAL_TRACE_DEBUG_GROUP(CommandBuffer, PushDebugGroup, String ? String->utf8String() : "");
	if (String)
	{
        String->retain();
		DebugGroups.Add(String);

		if (RenderCommandEncoder)
		{
			RenderCommandEncoder->pushDebugGroup(String);
		}
		else if (ComputeCommandEncoder)
		{
			ComputeCommandEncoder->pushDebugGroup(String);
		}
		else if (BlitCommandEncoder)
		{
			BlitCommandEncoder->pushDebugGroup(String);
		}
#if METAL_RHI_RAYTRACING
		else if (AccelerationStructureCommandEncoder)
		{
			AccelerationStructureCommandEncoder->pushDebugGroup(String);
		}
#endif
	}
}

void FMetal3CommandEncoder::PopDebugGroup(void)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, PopDebugGroup);
	if (DebugGroups.Num() > 0)
	{
        DebugGroups.Pop()->release();
		if (RenderCommandEncoder)
		{
			RenderCommandEncoder->popDebugGroup();
		}
		else if (ComputeCommandEncoder)
		{
			ComputeCommandEncoder->popDebugGroup();
		}
		else if (BlitCommandEncoder)
		{
			BlitCommandEncoder->popDebugGroup();
		}
#if METAL_RHI_RAYTRACING
		else if (AccelerationStructureCommandEncoder)
		{
			AccelerationStructureCommandEncoder->popDebugGroup();
		}
#endif
	}
}

void FMetal3CommandEncoder::SetRenderPassDescriptor(MTL::RenderPassDescriptor* RenderPass)
{
	check(RenderPass);

	if(RenderPass != RenderPassDesc)
	{
		RenderPassDesc = RenderPass;
		ResetStoreActions();
	}
	check(RenderPassDesc);

	ResetShaderBuffers();
}

void FMetal3CommandEncoder::SetViewport(MTL::Viewport const Viewport[], uint32 NumActive)
{
	check(RenderCommandEncoder);
	check(NumActive >= 1 && NumActive < ML_MaxViewports);
	METAL_TRACE_VIEWPORT(CommandBuffer, Viewport[0].originX, Viewport[0].originY, Viewport[0].width, Viewport[0].height, NumActive);
	if (NumActive == 1)
	{
		RenderCommandEncoder->setViewport(Viewport[0]);
	}
#if PLATFORM_MAC
	else
	{
		check(Device.SupportsFeature(EMetalFeaturesMultipleViewports));
		RenderCommandEncoder->setViewports(Viewport, NumActive);
	}
#endif
}

void FMetal3CommandEncoder::SetScissorRect(MTL::ScissorRect const Rect[], uint32 NumActive)
{
    check(RenderCommandEncoder);
	check(NumActive >= 1 && NumActive < ML_MaxViewports);
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetScissorRect);
	if (NumActive == 1)
	{
		RenderCommandEncoder->setScissorRect(Rect[0]);
	}
#if PLATFORM_MAC
	else
	{
		check(Device.SupportsFeature(EMetalFeaturesMultipleViewports));
		RenderCommandEncoder->setScissorRects(Rect, NumActive);
	}
#endif
}

#if METAL_RHI_RAYTRACING
void FMetal3CommandEncoder::SetShaderAccelerationStructure(MTL::FunctionType const FunctionType, MTLAccelerationStructurePtr AccelerationStructure, NS::UInteger const index)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetShaderAccelerationStructure);
	if (AccelerationStructure)
	{
		ShaderBuffers[uint32(FunctionType)].Bound |= (1 << index);
	}
	else
	{
		ShaderBuffers[uint32(FunctionType)].Bound &= ~(1 << index);
	}

	ShaderBuffers[uint32(FunctionType)].AccelerationStructure[index] = AccelerationStructure;
	ShaderBuffers[uint32(FunctionType)].Buffers[index] = nullptr;
	ShaderBuffers[uint32(FunctionType)].Bytes[index] = nullptr;
	ShaderBuffers[uint32(FunctionType)].Offsets[index] = 0;
	ShaderBuffers[uint32(FunctionType)].Usage[index] = MTL::ResourceUsage(0);

	SetShaderBufferInternal(FunctionType, index);
}
#endif // METAL_RHI_RAYTRACING

void FMetal3CommandEncoder::SetShaderBuffer(MTL::FunctionType const FunctionType, const FMetalBufferPtr& Buffer, NS::UInteger const Offset, NS::UInteger const Length, NS::UInteger index, MTL::ResourceUsage const Usage, EPixelFormat const Format, NS::UInteger const ElementRowPitch, const TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>>& ReferencedResources)
{
	METAL_TRACE_BUFFER(CommandBuffer, SetShaderBuffer, (uint8)FunctionType, (uint8)index, (uint32)Offset, (uint32)Length, Buffer ? (uint64)(uintptr_t)Buffer->GetMTLBuffer() : 0);
	check(index < ML_MaxBuffers);

    if(Buffer && (ShaderBuffers[uint32(FunctionType)].Bound & (1 << index)) &&
	   ShaderBuffers[uint32(FunctionType)].Buffers[index] == Buffer)
    {
		if(ShaderBuffers[uint32(FunctionType)].Offsets[index] != Offset ||
		   ShaderBuffers[uint32(FunctionType)].Usage[index] != Usage)
		{
			SetShaderBufferOffset(FunctionType, Offset, Length, index);
			ShaderBuffers[uint32(FunctionType)].Usage[index] = Usage;
			ShaderBuffers[uint32(FunctionType)].ReferencedResources[index] = ReferencedResources;
			ShaderBuffers[uint32(FunctionType)].SetBufferMetaData(index, Length, GMetalBufferFormats[Format].DataFormat, ElementRowPitch);
		}
	}
    else
    {
		if(Buffer)
		{
			ShaderBuffers[uint32(FunctionType)].Bound |= (1 << index);
		}
		else
		{
			ShaderBuffers[uint32(FunctionType)].Bound &= ~(1 << index);
		}
		ShaderBuffers[uint32(FunctionType)].Buffers[index] = Buffer;
		ShaderBuffers[uint32(FunctionType)].Bytes[index] = nullptr;
#if METAL_RHI_RAYTRACING
		ShaderBuffers[uint32(FunctionType)].AccelerationStructure[index] = nullptr;
#endif // METAL_RHI_RAYTRACING
		ShaderBuffers[uint32(FunctionType)].ReferencedResources[index] = ReferencedResources;
		ShaderBuffers[uint32(FunctionType)].Offsets[index] = Offset;
		ShaderBuffers[uint32(FunctionType)].Usage[index] = Usage;
		ShaderBuffers[uint32(FunctionType)].SetBufferMetaData(index, Length, GMetalBufferFormats[Format].DataFormat, ElementRowPitch);

		SetShaderBufferInternal(FunctionType, index);
    }
}

void FMetal3CommandEncoder::SetShaderData(MTL::FunctionType const FunctionType, FMetalBufferData* Data, NS::UInteger const Offset, NS::UInteger const Index, EPixelFormat const Format, NS::UInteger const ElementRowPitch)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetShaderData);
	check(Index < ML_MaxBuffers);

	if(Data)
	{
		ShaderBuffers[uint32(FunctionType)].Bound |= (1 << Index);
	}
	else
	{
		ShaderBuffers[uint32(FunctionType)].Bound &= ~(1 << Index);
	}

	ShaderBuffers[uint32(FunctionType)].Buffers[Index] = nullptr;
#if METAL_RHI_RAYTRACING
	ShaderBuffers[uint32(FunctionType)].AccelerationStructure[Index] = nullptr;
#endif // METAL_RHI_RAYTRACING
	ShaderBuffers[uint32(FunctionType)].ReferencedResources[Index].Empty();
	ShaderBuffers[uint32(FunctionType)].Bytes[Index] = Data;
	ShaderBuffers[uint32(FunctionType)].Offsets[Index] = Offset;
	ShaderBuffers[uint32(FunctionType)].Usage[Index] = MTL::ResourceUsageRead;
	ShaderBuffers[uint32(FunctionType)].SetBufferMetaData(Index, Data ? (Data->Len - Offset) : 0, GMetalBufferFormats[Format].DataFormat, ElementRowPitch);
	SetShaderBufferInternal(FunctionType, Index);
}

void FMetal3CommandEncoder::SetShaderBytes(MTL::FunctionType const FunctionType, uint8 const* Bytes, NS::UInteger const Length, NS::UInteger const Index)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetShaderBytes);
	check(Index < ML_MaxBuffers);

	if(Bytes && Length)
	{
		ShaderBuffers[uint32(FunctionType)].Bound |= (1 << Index);

		switch (FunctionType)
		{
			case MTL::FunctionTypeVertex:
				check(RenderCommandEncoder);
				RenderCommandEncoder->setVertexBytes(Bytes, Length, Index);
				break;
			case MTL::FunctionTypeFragment:
				check(RenderCommandEncoder);
				RenderCommandEncoder->setFragmentBytes(Bytes, Length, Index);
				break;
			case MTL::FunctionTypeKernel:
				check(ComputeCommandEncoder);
				ComputeCommandEncoder->setBytes(Bytes, Length, Index);
				break;
#if PLATFORM_SUPPORTS_MESH_SHADERS
			case MTL::FunctionTypeMesh:
				check(RenderCommandEncoder);
				RenderCommandEncoder->setMeshBytes(Bytes, Length, Index);
				break;
			case MTL::FunctionTypeObject:
				check(RenderCommandEncoder);
				RenderCommandEncoder->setObjectBytes(Bytes, Length, Index);
				break;
#endif
			default:
				check(false);
				break;
		}

		ShaderBuffers[uint32(FunctionType)].Buffers[Index] = nullptr;

#if METAL_RHI_RAYTRACING
		ShaderBuffers[uint32(FunctionType)].AccelerationStructure[Index] = nullptr;
#endif // METAL_RHI_RAYTRACING
		ShaderBuffers[uint32(FunctionType)].ReferencedResources[Index].Empty();
		ShaderBuffers[uint32(FunctionType)].Bytes[Index] = nullptr;
		ShaderBuffers[uint32(FunctionType)].Offsets[Index] = 0;
		ShaderBuffers[uint32(FunctionType)].Usage[Index] = MTL::ResourceUsageRead;
		ShaderBuffers[uint32(FunctionType)].SetBufferMetaData(Index, Length, GMetalBufferFormats[PF_Unknown].DataFormat, 0);
	}
	else
	{
		ShaderBuffers[uint32(FunctionType)].Bound &= ~(1 << Index);

#if METAL_RHI_RAYTRACING
		ShaderBuffers[uint32(FunctionType)].AccelerationStructure[Index] = nullptr;
#endif // METAL_RHI_RAYTRACING
		ShaderBuffers[uint32(FunctionType)].ReferencedResources[Index].Empty();
		ShaderBuffers[uint32(FunctionType)].Buffers[Index] = nullptr;
		ShaderBuffers[uint32(FunctionType)].Bytes[Index] = nullptr;
		ShaderBuffers[uint32(FunctionType)].Offsets[Index] = 0;
		ShaderBuffers[uint32(FunctionType)].Usage[Index] = MTL::ResourceUsage(0);
		ShaderBuffers[uint32(FunctionType)].SetBufferMetaData(Index, 0, GMetalBufferFormats[PF_Unknown].DataFormat, 0);
	}

	SetShaderBufferInternal(FunctionType, Index);
}

void FMetal3CommandEncoder::SetShaderBufferOffset(MTL::FunctionType FunctionType, NS::UInteger const Offset, NS::UInteger const Length, NS::UInteger const index)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetShaderBufferOffset);
	check(index < ML_MaxBuffers);
    checkf(ShaderBuffers[uint32(FunctionType)].Buffers[index] && (ShaderBuffers[uint32(FunctionType)].Bound & (1 << index)), TEXT("Buffer must already be bound"));
	ShaderBuffers[uint32(FunctionType)].Offsets[index] = Offset;
	ShaderBuffers[uint32(FunctionType)].SetBufferMetaData(index, Length, GMetalBufferFormats[PF_Unknown].DataFormat, 0);

	switch (FunctionType)
	{
		case MTL::FunctionTypeVertex:
			check (RenderCommandEncoder);
			RenderCommandEncoder->setVertexBufferOffset(Offset + ShaderBuffers[uint32(FunctionType)].Buffers[index]->GetOffset(), index);
			break;
		case MTL::FunctionTypeFragment:
			check(RenderCommandEncoder);
			RenderCommandEncoder->setFragmentBufferOffset(Offset + ShaderBuffers[uint32(FunctionType)].Buffers[index]->GetOffset(), index);
			break;
		case MTL::FunctionTypeKernel:
			check (ComputeCommandEncoder);
			ComputeCommandEncoder->setBufferOffset(Offset + ShaderBuffers[uint32(FunctionType)].Buffers[index]->GetOffset(), index);
			break;
#if PLATFORM_SUPPORTS_MESH_SHADERS
        case MTL::FunctionTypeObject:
			check(RenderCommandEncoder);
			RenderCommandEncoder->setObjectBufferOffset(Offset + ShaderBuffers[uint32(FunctionType)].Buffers[index]->GetOffset(), index);
            break;
        case MTL::FunctionTypeMesh:
			check(RenderCommandEncoder);
			RenderCommandEncoder->setMeshBufferOffset(Offset + ShaderBuffers[uint32(FunctionType)].Buffers[index]->GetOffset(), index);
			break;
#endif
		default:
			check(false);
			break;
	}
}

void FMetal3CommandEncoder::SetShaderTexture(MTL::FunctionType FunctionType, MTL::Texture* Texture, NS::UInteger index, MTL::ResourceUsage Usage)
{
	METAL_TRACE_TEXTURE(CommandBuffer, SetShaderTexture, (uint8)FunctionType, (uint8)index, (uint8)Usage, (uint64)(uintptr_t)Texture);
	check(index < ML_MaxTextures);
	switch (FunctionType)
	{
		case MTL::FunctionTypeVertex:
			check (RenderCommandEncoder);
			RenderCommandEncoder->setVertexTexture(Texture, index);
			break;
		case MTL::FunctionTypeFragment:
			check(RenderCommandEncoder);
			RenderCommandEncoder->setFragmentTexture(Texture, index);
			break;
		case MTL::FunctionTypeKernel:
			check (ComputeCommandEncoder);
			ComputeCommandEncoder->setTexture(Texture, index);
			break;
		default:
			check(false);
			break;
	}

	if (Texture)
	{
		uint8 Swizzle[4] = {0,0,0,0};
		static_assert(sizeof(Swizzle) == sizeof(uint32), "Swizzle must be 4 bytes");
		if (Texture->pixelFormat() == MTL::PixelFormatX32_Stencil8 || Texture->pixelFormat() == MTL::PixelFormatX24_Stencil8)
		{
			Swizzle[0] = Swizzle[1] = Swizzle[2] = Swizzle[3] = 1;
		}

		ShaderBuffers[uint32(FunctionType)].SetTextureSwizzle(index, Swizzle);
	}
}

void FMetal3CommandEncoder::SetShaderSamplerState(MTL::FunctionType FunctionType, MTL::SamplerState* Sampler, NS::UInteger index)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, SetShaderSamplerState);
	check(index < ML_MaxSamplers);
	switch (FunctionType)
	{
		case MTL::FunctionTypeVertex:
       		check (RenderCommandEncoder);
			RenderCommandEncoder->setVertexSamplerState(Sampler, index);
			break;
		case MTL::FunctionTypeFragment:
			check (RenderCommandEncoder);
			RenderCommandEncoder->setFragmentSamplerState(Sampler, index);
			break;
		case MTL::FunctionTypeKernel:
			check (ComputeCommandEncoder);
			ComputeCommandEncoder->setSamplerState(Sampler, index);
			break;
		default:
			check(false);
			break;
	}
}

void FMetal3CommandEncoder::UseIndirectArgumentResource(MTL::Texture* Texture, MTL::ResourceUsage const Usage)
{
	UseResource(Texture, Usage);
}

void FMetal3CommandEncoder::UseIndirectArgumentResource(FMetalBufferPtr Buffer, MTL::ResourceUsage const Usage)
{
    MTL::Buffer* MTLBuffer = Buffer->GetMTLBuffer();
	UseResource(MTLBuffer, Usage);
}

void FMetal3CommandEncoder::UseHeaps(TArray<MTL::Heap*> const& Heaps, const MTL::FunctionType Function)
{
	if (RenderCommandEncoder)
	{
		MTL::RenderStages RenderStage = (MTL::RenderStages)0;
		switch (Function)
		{
		case MTL::FunctionTypeVertex:
			RenderStage |= MTLRenderStageVertex;
			break;
		case MTL::FunctionTypeFragment:
			RenderStage |= MTLRenderStageFragment;
			break;
		#if PLATFORM_SUPPORTS_MESH_SHADERS
		case MTL::FunctionTypeMesh:
			RenderStage |= MTLRenderStageMesh;
			break;
		case MTL::FunctionTypeObject:
			RenderStage |= MTLRenderStageObject;
			break;
		#endif
		default:
			checkNoEntry();
			break;
		}

		RenderCommandEncoder->useHeaps(Heaps.GetData(), Heaps.Num(), RenderStage);
	}
	else if (ComputeCommandEncoder)
	{
		ComputeCommandEncoder->useHeaps(Heaps.GetData(), Heaps.Num());
	}
}

void FMetal3CommandEncoder::UseResource(MTL::Resource* Resource, MTL::ResourceUsage const Usage)
{
	// TODO: Rework residency caching (current one is broken)
    auto IsAlreadyResident = ResourceUsage.Find(Resource);
    if (!IsAlreadyResident)
    {
        ResourceUsage.Add(Resource, Usage);
    }
    else if (Usage != *IsAlreadyResident)
    {
        ResourceUsage[Resource] = Usage;
    }
    else
    {
        return;
    }

    if (RenderCommandEncoder)
    {
		RenderCommandEncoder->useResource(Resource, Usage);
    }
    else if (ComputeCommandEncoder)
    {
		ComputeCommandEncoder->useResource(Resource, Usage);
    }
}

void FMetal3CommandEncoder::UseResources(TArray<MTL::Resource*> const& Resources, MTL::ResourceUsage const Usage, MTL::RenderStages RenderStages)
{
	if (RenderCommandEncoder)
	{
		checkSlow(RenderStages != 0);
		RenderCommandEncoder->useResources(Resources.GetData(), Resources.Num(), Usage, RenderStages);
	}
	else if (ComputeCommandEncoder)
	{
		ComputeCommandEncoder->useResources(Resources.GetData(), Resources.Num(), Usage);
	}
}

void FMetal3CommandEncoder::SetShaderBufferInternal(MTL::FunctionType Function, uint32 Index)
{
	FMetalBufferBindings& Binding = ShaderBuffers[uint32(Function)];

    NS::UInteger Offset = Binding.Offsets[Index];

	bool bBufferHasBytes = Binding.Bytes[Index] != nullptr;

	TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>> ReferencedResources = ShaderBuffers[uint32(Function)].ReferencedResources[Index];
	switch (Function)
	{
	case MTL::FunctionTypeKernel:
		for (TTuple<MTL::Resource*, MTL::ResourceUsage>& ReferencedResource : ReferencedResources)
		{
			ComputeCommandEncoder->useResource(
				ReferencedResource.Key,
				ReferencedResource.Value
			);
		}
		break;
	case MTL::FunctionTypeVertex:
		for (TTuple<MTL::Resource*, MTL::ResourceUsage>& ReferencedResource : ReferencedResources)
		{
			RenderCommandEncoder->useResource(
				ReferencedResource.Key,
				ReferencedResource.Value,
				MTL::RenderStageVertex
			);
		}
		break;
	case MTL::FunctionTypeFragment:
		for (TTuple<MTL::Resource*, MTL::ResourceUsage>& ReferencedResource : ReferencedResources)
		{
			RenderCommandEncoder->useResource(
				ReferencedResource.Key,
				ReferencedResource.Value,
				MTL::RenderStageFragment
			);
		}
		break;
#if PLATFORM_SUPPORTS_MESH_SHADERS
    case MTL::FunctionTypeObject:
        for (TTuple<MTL::Resource*, MTL::ResourceUsage>& ReferencedResource : ReferencedResources)
		{
			RenderCommandEncoder->useResource(
				ReferencedResource.Key,
				ReferencedResource.Value,
				MTL::RenderStageObject
			);
		}
        break;
    case MTL::FunctionTypeMesh:
       for (TTuple<MTL::Resource*, MTL::ResourceUsage>& ReferencedResource : ReferencedResources)
		{
			RenderCommandEncoder->useResource(
				ReferencedResource.Key,
				ReferencedResource.Value,
				MTL::RenderStageMesh
			);
		}
        break;
#endif // PLATFORM_SUPPORTS_MESH_SHADERS
	default:
		checkNoEntry();
		break;
	};

	FMetalBufferPtr Buffer = Binding.Buffers[Index];
#if METAL_RHI_RAYTRACING
	MTLAccelerationStructurePtr AS = ShaderBuffers[uint32(Function)].AccelerationStructure[Index];
	if (AS)
	{
		switch (Function)
		{
		case MTL::FunctionTypeKernel:
			ShaderBuffers[uint32(Function)].Bound |= (1 << Index);
			check(ComputeCommandEncoder);
			ComputeCommandEncoder->useResource(AS.get(), MTL::ResourceUsageRead);
			ComputeCommandEncoder->setAccelerationStructure(AS.get(), Index);
			break;
		default:
			checkNoEntry();
			break;
		}
	}
	else
#endif // METAL_RHI_RAYTRACING
	if (Buffer)
	{
#if METAL_DEBUG_OPTIONS
		if(Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelValidation)
		{
			ActiveBuffers.Add(Buffer);
		}
#endif
        MTL::Buffer* MTLBuffer = Buffer->GetMTLBuffer();
		switch (Function)
		{
			case MTL::FunctionTypeVertex:
				Binding.Bound |= (1 << Index);
				check(RenderCommandEncoder);
				RenderCommandEncoder->setVertexBuffer(MTLBuffer, Offset + Buffer->GetOffset(), Index);
				break;

			case MTL::FunctionTypeFragment:
				Binding.Bound |= (1 << Index);
				check(RenderCommandEncoder);
				RenderCommandEncoder->setFragmentBuffer(MTLBuffer, Offset + Buffer->GetOffset(), Index);
				break;

			case MTL::FunctionTypeKernel:
				Binding.Bound |= (1 << Index);
				check(ComputeCommandEncoder);
				ComputeCommandEncoder->setBuffer(MTLBuffer, Offset + Buffer->GetOffset(), Index);
				break;

 #if PLATFORM_SUPPORTS_MESH_SHADERS
            case MTL::FunctionTypeObject:
				Binding.Bound |= (1 << Index);
				check(RenderCommandEncoder);
				RenderCommandEncoder->setObjectBuffer(MTLBuffer, Offset + Buffer->GetOffset(), Index);
				break;

            case MTL::FunctionTypeMesh:
				Binding.Bound |= (1 << Index);
				check(RenderCommandEncoder);
				RenderCommandEncoder->setMeshBuffer(MTLBuffer, Offset + Buffer->GetOffset(), Index);
				break;
#endif // PLATFORM_SUPPORTS_MESH_SHADERS

			default:
				check(false);
				break;
		}
	}
	else if (bBufferHasBytes)
	{
		uint8 const* Bytes = (((uint8 const*)Binding.Bytes[Index]->Data) + Binding.Offsets[Index]);
		uint32 Len = Binding.Bytes[Index]->Len - Binding.Offsets[Index];

		switch (Function)
		{
            case MTL::FunctionTypeVertex:
				Binding.Bound |= (1 << Index);
				check(RenderCommandEncoder);
				RenderCommandEncoder->setVertexBytes(Bytes, Len, Index);
				break;

			case MTL::FunctionTypeFragment:
				Binding.Bound |= (1 << Index);
				check(RenderCommandEncoder);
				RenderCommandEncoder->setFragmentBytes(Bytes, Len, Index);
				break;

			case MTL::FunctionTypeKernel:
				Binding.Bound |= (1 << Index);
				check(ComputeCommandEncoder);
				ComputeCommandEncoder->setBytes(Bytes, Len, Index);
				break;

#if PLATFORM_SUPPORTS_MESH_SHADERS
            case MTL::FunctionTypeObject:
                Binding.Bound |= (1 << Index);
                check(RenderCommandEncoder);
				RenderCommandEncoder->setObjectBytes(Bytes, Len, Index);
				break;

            case MTL::FunctionTypeMesh:
                Binding.Bound |= (1 << Index);
                check(RenderCommandEncoder);
				RenderCommandEncoder->setMeshBytes(Bytes, Len, Index);
				break;
#endif // PLATFORM_SUPPORTS_MESH_SHADERS

			default:
				check(false);
				break;
		}
	}
}

void FMetal3CommandEncoder::FillBuffer(MTL::Buffer* Buffer, NS::Range Range, uint8 Value)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, FillBuffer);
	check(Buffer);

	MTL::BlitCommandEncoder* Encoder = GetBlitCommandEncoder();
	check(Encoder);
	Encoder->fillBuffer(Buffer, Range, Value);
}

void FMetal3CommandEncoder::CopyFromTextureToBuffer(MTL::Texture* Texture, uint32 SourceSlice, uint32 SourceLevel, MTL::Origin SourceOrigin, MTL::Size SourceSize, FMetalBufferPtr DestBuffer, uint32 DestOffset, uint32 DestBytesPerRow, uint32 DestBytesPerImage, MTL::BlitOption Options)
{
	METAL_TRACE_COPY_TEXTURE_TO_BUFFER(CommandBuffer, (uint64)(uintptr_t)Texture, SourceSlice, SourceLevel, DestBuffer ? (uint64)(uintptr_t)DestBuffer->GetMTLBuffer() : 0, DestOffset, SourceSize.width, SourceSize.height, SourceSize.depth);
	MTL::BlitCommandEncoder* Encoder = GetBlitCommandEncoder();
	check(Encoder);

	if (Texture)
	{
		Encoder->copyFromTexture(
			Texture,
			SourceSlice,
			SourceLevel,
			SourceOrigin,
			SourceSize,
			DestBuffer->GetMTLBuffer(),
			DestOffset + DestBuffer->GetOffset(),
			DestBytesPerRow,
			DestBytesPerImage,
			Options
		);
	}
}

void FMetal3CommandEncoder::CopyFromBufferToTexture(FMetalBufferPtr SourceBuffer, uint32 SourceOffset, uint32 SourceBytesPerRow, uint32 SourceBytesPerImage, MTL::Size SourceSize, MTL::Texture* DestTexture, uint32 DestSlice, uint32 DestLevel, MTL::Origin DestOrigin, MTL::BlitOption Options)
{
	METAL_TRACE_COPY_BUFFER_TO_TEXTURE(CommandBuffer, SourceBuffer ? (uint64)(uintptr_t)SourceBuffer->GetMTLBuffer() : 0, SourceOffset, (uint64)(uintptr_t)DestTexture, DestSlice, DestLevel, SourceSize.width, SourceSize.height, SourceSize.depth);
	MTL::BlitCommandEncoder* Encoder = GetBlitCommandEncoder();
	check(Encoder);

	if (Options == MTL::BlitOptionNone)
	{
		Encoder->copyFromBuffer(SourceBuffer->GetMTLBuffer(), SourceOffset + SourceBuffer->GetOffset(), SourceBytesPerRow, SourceBytesPerImage, SourceSize,
								DestTexture, DestSlice, DestLevel, DestOrigin);
	}
	else
	{
		Encoder->copyFromBuffer(SourceBuffer->GetMTLBuffer(), SourceOffset + SourceBuffer->GetOffset(), SourceBytesPerRow, SourceBytesPerImage, SourceSize,
								DestTexture, DestSlice, DestLevel, DestOrigin, Options);
	}
}

void FMetal3CommandEncoder::CopyFromTextureToTexture(MTL::Texture* SourceTexture, uint32 SourceSlice, uint32 SourceLevel, MTL::Origin SourceOrigin, MTL::Size SourceSize, MTL::Texture* DestTexture, uint32 DestSlice, uint32 DestLevel, MTL::Origin DestOrigin)
{
	METAL_TRACE_COPY_TEXTURE_TO_TEXTURE(CommandBuffer, (uint64)(uintptr_t)SourceTexture, SourceSlice, SourceLevel, (uint64)(uintptr_t)DestTexture, DestSlice, DestLevel, SourceSize.width, SourceSize.height, SourceSize.depth);
	MTL::BlitCommandEncoder* Encoder = GetBlitCommandEncoder();
	check(Encoder);

	Encoder->copyFromTexture(SourceTexture, SourceSlice, SourceLevel, SourceOrigin, SourceSize, DestTexture, DestSlice, DestLevel, DestOrigin);
}

void FMetal3CommandEncoder::CopyFromTextureToTexture(MTL::Texture* SourceTexture, MTL::Texture* DestTexture)
{
	METAL_TRACE_COPY_TEXTURE_TO_TEXTURE(CommandBuffer, (uint64)(uintptr_t)SourceTexture, 0, 0, (uint64)(uintptr_t)DestTexture, 0, 0, SourceTexture->width(), SourceTexture->height(), SourceTexture->depth());
	MTL::BlitCommandEncoder* Encoder = GetBlitCommandEncoder();
	check(Encoder);

	Encoder->copyFromTexture(SourceTexture, DestTexture);
}

void FMetal3CommandEncoder::CopyFromBufferToBuffer(FMetalBufferPtr SourceBuffer, NS::UInteger SourceOffset, FMetalBufferPtr DestBuffer, NS::UInteger DestOffset, NS::UInteger Size)
{
	METAL_TRACE_COPY_BUFFER_TO_BUFFER(CommandBuffer, SourceBuffer ? (uint64)(uintptr_t)SourceBuffer->GetMTLBuffer() : 0, SourceOffset, DestBuffer ? (uint64)(uintptr_t)DestBuffer->GetMTLBuffer() : 0, DestOffset, Size);
	MTL::BlitCommandEncoder* Encoder = GetBlitCommandEncoder();
	check(Encoder);

	Encoder->copyFromBuffer(
		SourceBuffer->GetMTLBuffer(),
		SourceOffset + SourceBuffer->GetOffset(),
		DestBuffer->GetMTLBuffer(),
		DestOffset + DestBuffer->GetOffset(),
		Size
	);
}

#if METAL_RHI_RAYTRACING

void FMetal3CommandEncoder::BuildAccelerationStructure(MTL::AccelerationStructure* AccelerationStructure, MTL::AccelerationStructureDescriptor* Descriptor, MTL::Buffer* ScratchBuffer, NS::UInteger ScratchBufferOffset)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, BuildAccelerationStructure);
	MTL::AccelerationStructureCommandEncoder* Encoder = GetAccelerationStructureCommandEncoder();
	check(Encoder);
	Encoder->buildAccelerationStructure(AccelerationStructure, Descriptor, ScratchBuffer, ScratchBufferOffset);
}

void FMetal3CommandEncoder::RefitAccelerationStructure(MTL::AccelerationStructure* SourceAccelerationStructure, MTL::AccelerationStructureDescriptor* Descriptor, MTL::AccelerationStructure* DestinationAccelerationStructure, MTL::Buffer* ScratchBuffer, NS::UInteger ScratchBufferOffset)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, RefitAccelerationStructure);
	MTL::AccelerationStructureCommandEncoder* Encoder = GetAccelerationStructureCommandEncoder();
	check(Encoder);
	Encoder->refitAccelerationStructure(SourceAccelerationStructure, Descriptor, DestinationAccelerationStructure, ScratchBuffer, ScratchBufferOffset);
}

void FMetal3CommandEncoder::WriteCompactedAccelerationStructureSize(MTL::AccelerationStructure* AccelerationStructure, MTL::Buffer* Buffer, NS::UInteger Offset)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, WriteCompactedAccelerationStructureSize);
	MTL::AccelerationStructureCommandEncoder* Encoder = GetAccelerationStructureCommandEncoder();
	check(Encoder);
	// Write the full 64-bit size: callers read uint64 values (see FRayTracingGeometryBuildParams::CompactedSizeOutputBuffer)
	Encoder->writeCompactedAccelerationStructureSize(AccelerationStructure, Buffer, Offset, MTL::DataTypeULong);
}

void FMetal3CommandEncoder::CopyAndCompactAccelerationStructure(MTL::AccelerationStructure* SourceAccelerationStructure, MTL::AccelerationStructure* DestinationAccelerationStructure)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CopyAndCompactAccelerationStructure);
	MTL::AccelerationStructureCommandEncoder* Encoder = GetAccelerationStructureCommandEncoder();
	check(Encoder);
	Encoder->copyAndCompactAccelerationStructure(SourceAccelerationStructure, DestinationAccelerationStructure);
}

void FMetal3CommandEncoder::CopyAccelerationStructure(MTL::AccelerationStructure* SourceAccelerationStructure, MTL::AccelerationStructure* DestinationAccelerationStructure)
{
	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CopyAccelerationStructure);
	MTL::AccelerationStructureCommandEncoder* Encoder = GetAccelerationStructureCommandEncoder();
	check(Encoder);
	Encoder->copyAccelerationStructure(SourceAccelerationStructure, DestinationAccelerationStructure);
}

#endif // METAL_RHI_RAYTRACING

void FMetal3CommandEncoder::DrawPrimitives(MTL::PrimitiveType PrimitiveType, uint64 VertexStart, uint64 VertexCount, uint64 InstanceCount, uint64 BaseInstance, bool bBindless)
{
	check(IsRenderCommandEncoderActive());

#if METAL_USE_METAL_SHADER_CONVERTER
	if (bBindless)
	{
		IRRuntimeDrawPrimitives(RenderCommandEncoder.get(), PrimitiveType, VertexStart, VertexCount, InstanceCount, BaseInstance);
	}
	else
#endif
	{
		RenderCommandEncoder->drawPrimitives(PrimitiveType, VertexStart, VertexCount, InstanceCount);
	}
}

void FMetal3CommandEncoder::DrawPrimitivesIndirect(MTL::PrimitiveType PrimitiveType, FMetalBufferPtr IndirectBuffer, uint64 IndirectBufferOffset, bool bBindless)
{
	check(IsRenderCommandEncoderActive());
	check(IndirectBuffer);

#if METAL_USE_METAL_SHADER_CONVERTER
	if (bBindless)
	{
		RenderCommandEncoder->useResource(IndirectBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);
		IRRuntimeDrawPrimitives(RenderCommandEncoder.get(), PrimitiveType, IndirectBuffer->GetMTLBuffer(), IndirectBuffer->GetOffset() + IndirectBufferOffset);
	}
	else
#endif
	{
		RenderCommandEncoder->drawPrimitives(PrimitiveType, IndirectBuffer->GetMTLBuffer(), IndirectBuffer->GetOffset() + IndirectBufferOffset);
	}
}

void FMetal3CommandEncoder::DrawIndexedPrimitives(MTL::PrimitiveType PrimitiveType, uint64 IndexCount, MTL::IndexType IndexType, FMetalBufferPtr IndexBuffer, uint64 IndexBufferOffset, uint64 InstanceCount, int64 BaseVertex, uint64 BaseInstance, bool bBindless)
{
	check(IsRenderCommandEncoderActive());
	check(IndexBuffer);

#if METAL_USE_METAL_SHADER_CONVERTER
	if (bBindless)
	{
		RenderCommandEncoder->useResource(IndexBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);
		IRRuntimeDrawIndexedPrimitives(RenderCommandEncoder.get(), PrimitiveType, IndexCount, IndexType, IndexBuffer->GetMTLBuffer(), IndexBuffer->GetOffset() + IndexBufferOffset, InstanceCount, BaseVertex, BaseInstance);
	}
	else
#endif
	{
		if (GRHISupportsBaseVertexIndex && GRHISupportsFirstInstance)
		{
			RenderCommandEncoder->drawIndexedPrimitives(PrimitiveType, IndexCount, IndexType,
				IndexBuffer->GetMTLBuffer(), IndexBuffer->GetOffset() + IndexBufferOffset,
				InstanceCount, BaseVertex, BaseInstance);
		}
		else
		{
			RenderCommandEncoder->drawIndexedPrimitives(PrimitiveType, IndexCount, IndexType,
				IndexBuffer->GetMTLBuffer(), IndexBuffer->GetOffset() + IndexBufferOffset,
				InstanceCount);
		}
	}
}

void FMetal3CommandEncoder::DrawIndexedPrimitivesIndirect(MTL::PrimitiveType PrimitiveType, MTL::IndexType IndexType, FMetalBufferPtr IndexBuffer, FMetalBufferPtr IndirectBuffer, uint64 IndirectBufferOffset, bool bBindless)
{
	check(IsRenderCommandEncoderActive());
	check(IndexBuffer);
	check(IndirectBuffer);

#if METAL_USE_METAL_SHADER_CONVERTER
	if (bBindless)
	{
		RenderCommandEncoder->useResource(IndirectBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);
		RenderCommandEncoder->useResource(IndexBuffer->GetMTLBuffer(), MTL::ResourceUsageRead);
		IRRuntimeDrawIndexedPrimitives(RenderCommandEncoder.get(), PrimitiveType, IndexType, IndexBuffer->GetMTLBuffer(), IndexBuffer->GetOffset(), IndirectBuffer->GetMTLBuffer(), IndirectBuffer->GetOffset() + IndirectBufferOffset);
	}
	else
#endif
	{
		RenderCommandEncoder->drawIndexedPrimitives(PrimitiveType, IndexType,
			IndexBuffer->GetMTLBuffer(), IndexBuffer->GetOffset(),
			IndirectBuffer->GetMTLBuffer(), IndirectBuffer->GetOffset() + IndirectBufferOffset);
	}
}
