// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "RHIUtilities.h"
#include "RHICoreShader.h"
#include "RHIUniformBufferUtilities.h"

// WebGPU's default minUniformBufferOffsetAlignment.
static constexpr uint32 WebGPUUniformBlockOffsetAlignment = 256u;

static int GDrawMode = 0x0;
static FAutoConsoleVariableRef CVarWasmDrawMode(
	TEXT("wasm.drawmode"),
	GDrawMode,
	TEXT("Debugging for wasm."));

void SetBinding(FWebGPUShaderSetup* Shader, int BindingIndex, wgpu::TextureView Texture)
{
	for (int Index = 0; Index < Shader->BGEntries.Num(); Index++)
	{
		if (Shader->BGEntries[Index].binding == BindingIndex)
		{
			// make sure we expected a texture
			if (Shader->BGLEntries[Index].texture.sampleType != wgpu::TextureSampleType::Undefined ||
				Shader->BGLEntries[Index].storageTexture.format != wgpu::TextureFormat::Undefined)
			{
				Shader->BGEntries[Index].textureView = Texture;
				Shader->BGEntries[Index].sampler = nullptr;
				Shader->BGEntries[Index].buffer = nullptr;
			}
		}
	}
}

void SetBinding(FWebGPUShaderSetup* Shader, int BindingIndex, wgpu::Sampler Sampler)
{
	for (int Index = 0; Index < Shader->BGEntries.Num(); Index++)
	{
		if (Shader->BGEntries[Index].binding == BindingIndex)
		{
			// make sure we expected a sampler
			if (Shader->BGLEntries[Index].sampler.type != wgpu::SamplerBindingType::Undefined)
			{
				Shader->BGEntries[Index].sampler = Sampler;
				Shader->BGEntries[Index].textureView = nullptr;
				Shader->BGEntries[Index].buffer = nullptr;
			}
		}
	}
}

void SetBinding(FWebGPUShaderSetup* Shader, int BindingIndex, wgpu::Buffer Buffer, uint64 BufferSize, uint64 BufferOffset)
{
	for (int Index = 0; Index < Shader->BGEntries.Num(); Index++)
	{
		if (Shader->BGEntries[Index].binding == BindingIndex)
		{
			// make sure we expected a buffer
			if (Shader->BGLEntries[Index].buffer.type != wgpu::BufferBindingType::Undefined)
			{
				Shader->BGEntries[Index].buffer = Buffer;
				Shader->BGEntries[Index].offset = BufferOffset;
				Shader->BGEntries[Index].size = BufferSize;
				Shader->BGEntries[Index].textureView = nullptr;
				Shader->BGEntries[Index].sampler = nullptr;
			}
		}
	}
}

void DumpShaderInfo(FWebGPUShaderSetup* ShaderSetup)
{
#if WEBGPU_ENABLE_BINDING_DEBUG_NAMES
	printf("=========================================\n");
	printf("Code is:\n%s\n", TCHAR_TO_ANSI(*ShaderSetup->OriginalSource));
//	printf("=========================================\n");
//	printf("HLSL is:\n%s\n", TCHAR_TO_ANSI(*ShaderSetup->HlslSource));
	printf("=========================================\n");
	printf("Bindings\n");
	int Index = 0;
	for (FWebGPUShaderHeader::FBindingInfo& Info : ShaderSetup->Header.Bindings)
	{
		printf("  %s: binding index: %d, Type: %u\n", TCHAR_TO_ANSI(*Info.DebugName), Index++, Info.DescriptorType);
	}
	printf("=========================================\n");
	printf("UniformBuffer Data\n");
	Index = 0;
	for (FWebGPUShaderHeader::FUniformBufferInfo& Info : ShaderSetup->Header.UniformBufferInfos)
	{
		printf("  binding index: %d, Hash: %x, HasResources?: %d\n", Index++, Info.LayoutHash, Info.bHasResources);
	}
	printf("=========================================\n");
	printf("BGLs\n");
	for (wgpu::BindGroupLayoutEntry& Info : ShaderSetup->BGLEntries)
	{
		printf("  [%u] texture: %d, storageTexture: %d, sampler: %d, buffer: %d\n", Info.binding, (int)Info.texture.sampleType, (int)Info.storageTexture.format,
			   (int)Info.sampler.type, (int)Info.buffer.type);
	}
	printf("=========================================\n");
	printf("BGs\n");
	for (wgpu::BindGroupEntry& Info : ShaderSetup->BGEntries)
	{
		printf("  binding: %u, texture: %p, sampler: %p, buffer: %p\n", Info.binding, Info.textureView.Get(), Info.sampler.Get(), Info.buffer.Get());
		
	}
	printf("=========================================\n");
	printf("SRT:\n");
	printf("  %d Textures:\n", ShaderSetup->BackupSRT.GetTextureMap().Num());
	for (int SRTIndex : ShaderSetup->BackupSRT.GetTextureMap())
	{
		printf("    binding: %d, resource index: %d, buffer index: %d\n", FRHIResourceTableEntry::GetBindIndex(SRTIndex), FRHIResourceTableEntry::GetResourceIndex(SRTIndex), FRHIResourceTableEntry::GetUniformBufferIndex(SRTIndex));
	}
	printf("  %d SRVs:\n", ShaderSetup->BackupSRT.GetShaderResourceViewMap().Num());
	for (int SRTIndex : ShaderSetup->BackupSRT.GetShaderResourceViewMap())
	{
		printf("    binding: %d, resource index: %d, buffer index: %d\n", FRHIResourceTableEntry::GetBindIndex(SRTIndex), FRHIResourceTableEntry::GetResourceIndex(SRTIndex), FRHIResourceTableEntry::GetUniformBufferIndex(SRTIndex));
	}
	printf("  %d UAVs:\n", ShaderSetup->BackupSRT.GetUnorderedAccessViewMap().Num());
	for (int SRTIndex : ShaderSetup->BackupSRT.GetUnorderedAccessViewMap())
	{
		printf("    binding: %d, resource index: %d, buffer index: %d\n", FRHIResourceTableEntry::GetBindIndex(SRTIndex), FRHIResourceTableEntry::GetResourceIndex(SRTIndex), FRHIResourceTableEntry::GetUniformBufferIndex(SRTIndex));
	}
	printf("=========================================\n"); 
#endif
}


//template <class PendingStateType>
struct FWebGPUResourceBinder
{
	FWebGPUGraphicsPipelineState* PSO;
	FWebGPUShaderSetup* Shader;

	//FVulkanCommandListContext& Context;
	//const EShaderFrequency Frequency;
	//const TArray<FDescriptorSetRemappingInfo::FRemappingInfo>& GlobalRemappingInfo;
	//PendingStateType* PendingState;

	//FVulkanResourceBinder(FVulkanCommandListContext& InContext, EShaderFrequency InFrequency, const TArray<FDescriptorSetRemappingInfo::FRemappingInfo>& InGlobalRemappingInfo, PendingStateType* InPendingState)
	//	: Context(InContext)
	//	, Frequency(InFrequency)
	//	, GlobalRemappingInfo(InGlobalRemappingInfo)
	//	, PendingState(InPendingState)
	//{
	//}

	void SetUAV(FRHIUnorderedAccessView* UAV, uint8 Index, bool bClearResources = false)
	{
		printf("BINDER::SetUAV %d\n", Index);
		if (bClearResources)
		{
			//Context.ClearShaderResources(UAV);
		}

//		PendingState->SetUAVForUBResource(GlobalRemappingInfo[Index].NewDescriptorSet, GlobalRemappingInfo[Index].NewBindingIndex, ResourceCast(UAV));
	}

	void SetSRV(FRHIShaderResourceView* InSRV, uint8 Binding)
	{
		FWebGPUShaderResourceView* SRV = (FWebGPUShaderResourceView*)InSRV;
		if (SRV->IsTexture())
		{
			SetBinding(Shader, Binding, SRV->GetActiveTexture());
		}
		else
		{
			SetBinding(Shader, Binding, SRV->GetActiveBuffer(), SRV->GetBuffer()->GetSize(), 0);
//			check(Entry.buffer.GetMapState() != wgpu::BufferMapState::Mapped);
//			check(Entry.buffer.GetMapState() != wgpu::BufferMapState::Pending);
		}
	}

	void SetTexture(FRHITexture* TextureRHI, uint8 Binding)
	{
//		DumpShaderInfo(Shader);

		FWebGPUTexture* Texture = ResourceCast(TextureRHI);
		SetBinding(Shader, Binding, Texture->TextureView);
	}

	void SetSampler(FRHISamplerState* SamplerRHI, uint8 Binding)
	{
//		printf("BINDER::SetSampler %d\n", Binding);

		FWebGPUSamplerState* Sampler = ResourceCast(SamplerRHI);
		SetBinding(Shader, Binding, Sampler->State);
	}

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	void SetResourceCollection(FRHIResourceCollection* ResourceCollection, uint32 Index)
	{
		//FVulkanResourceCollection* VulkanResourceCollection = ResourceCast(ResourceCollection);
		//SetSRV(VulkanResourceCollection->GetShaderResourceView(), Index);
	}
#endif

	void SetUniformBlock(FRHIShaderResourceView* InSRV, uint8 Binding)
	{
		FWebGPUShaderResourceView* SRV = ResourceCast(InSRV);
		const uint32 ViewOffset = SRV->GetDesc().Buffer.SRV.OffsetInBytes;
		UE::RHI::Private::ValidateUniformBlockBind(*SRV, ViewOffset, SRV->UniformBlockDynamicOffset, WebGPUUniformBlockOffsetAlignment);

		SetBinding(Shader, Binding, SRV->GetActiveBuffer(), UE::RHI::Private::GetUniformBlockBindSize(*SRV), ViewOffset + SRV->UniformBlockDynamicOffset);
	}
};

void FWebGPURHI::RHISetUniformBlockOffset(FRHIShaderResourceView* InSRV, uint32 InDynamicOffset)
{
	check(InSRV);
	FWebGPUShaderResourceView* SRV = ResourceCast(InSRV);
	UE::RHI::Private::ValidateUniformBlockBind(*SRV, SRV->GetDesc().Buffer.SRV.OffsetInBytes, InDynamicOffset, WebGPUUniformBlockOffsetAlignment);

	// Bind groups and the resource table walk are redone for every draw, so the offset is picked up by the next one.
	SRV->UniformBlockDynamicOffset = InDynamicOffset;
}


template <class ShaderType>
bool FWebGPURHI::SetResourcesFromTables(ShaderType* Shader, EShaderFrequency Frequency)
{
	checkSlow(Shader);

//	printf("SetResou5rceFromTables: Dirty Buffers: %x\n", DirtyUniformBuffers[Frequency]);

	if (Frequency == SF_Compute)
	{
//		const TArray<FDescriptorSetRemappingInfo::FRemappingInfo>& GlobalRemappingInfo =
//			PendingComputeState->CurrentState->GetComputePipelineDescriptorInfo().GetGlobalRemappingInfo();
//
//		FVulkanResourceBinder Binder(*this, Frequency, GlobalRemappingInfo, PendingComputeState);
//		UE::RHICore::SetResourcesFromTables(
//			Binder
//			, *Shader
//			, DirtyUniformBuffers[Frequency]
//			, BoundUniformBuffers[Frequency]
//#if ENABLE_RHI_VALIDATION
//			, Tracker
//#endif
//		);
	}
	else
	{
		int DirtyBits = 0xFF;
		for (int i = 0; i < UE_ARRAY_COUNT(WebGPUGlobals.BoundUniformBuffers[Frequency]); i++)
		{
			if (Shader->GetShaderResourceTable().GetResourceTableBits() & WebGPUGlobals.DirtyUniformBuffers[Frequency] & (1 << i))
			{
				if (WebGPUGlobals.BoundUniformBuffers[Frequency][i])
				{
					//printf("  [%d][%d:%p]\n", Frequency, i, WebGPUGlobals.BoundUniformBuffers[Frequency][i]);
					//printf("    %s -- hash: %x -- Resources:\n",
					//	WebGPUGlobals.BoundUniformBuffers[Frequency][i]->DebugName.Get(),
					//	WebGPUGlobals.BoundUniformBuffers[Frequency][i]->GetLayout().GetHash());
					//const TArray<TRefCountPtr<FRHIResource>>& ResTable = WebGPUGlobals.BoundUniformBuffers[Frequency][i]->GetResourceTable();
					//for (auto Res : ResTable)
					//{
					//	printf("      [%p] Owner: %s, Type: %d\n", Res.GetReference(), TCHAR_TO_ANSI(*Res->GetOwnerName().ToString()), (int)Res->GetType());
					//}
				}
				else
				{
					DirtyBits ^= (1 << i);
//					static bool shown=false;
//					if (!shown)
//					DumpShaderInfo(Shader);
//					shown = true;
//					
//					printf("  MISSING UNIFORM BUFFER: [%d][%d:%p]\n", Frequency, i, WebGPUGlobals.BoundUniformBuffers[Frequency][i]);
//					return false;
					//DumpShaderInfo(Shader);
					//UE_FORCE_CRASH();
				}
			}
		}
		FWebGPUResourceBinder Binder;
		Binder.PSO = CurrentPSO;
		Binder.Shader = Shader;
		//const TArray<FDescriptorSetRemappingInfo::FRemappingInfo>& GlobalRemappingInfo =
		//	PendingGfxState->CurrentState->GetGfxPipelineDescriptorInfo().GetGlobalRemappingInfo(ShaderStage::GetStageForFrequency(Frequency));



		//FVulkanResourceBinder Binder(*this, Frequency, GlobalRemappingInfo, PendingGfxState);
		UE::RHI::Private::SetUniformBufferResourcesFromTables(
			Binder
			, *Shader
			, DirtyBits //WebGPUGlobals.DirtyUniformBuffers[Frequency]
			, WebGPUGlobals.BoundUniformBuffers[Frequency]
#if ENABLE_RHI_VALIDATION
			, nullptr //Tracker
#endif
		);
	}

	return true;
}

bool FWebGPURHI::CommitGraphicsResourceTables()
{
	if (FWebGPUVertexShader* Shader = CurrentPSO->VertexShader.GetReference())
	{
		if (!SetResourcesFromTables(Shader, SF_Vertex))
		{
			return false;
		}
	}

	if (FWebGPUPixelShader* Shader = CurrentPSO->PixelShader.GetReference())
	{
		if (!SetResourcesFromTables(Shader, SF_Pixel))
		{
			return false;
		}
	}

#if PLATFORM_SUPPORTS_MESH_SHADERS
	// :todo-jn: mesh shaders
	//if (const FVulkanShader* Shader = PendingGfxState->GetCurrentShader(SF_Mesh))
	//{
	//  checkSlow(Shader->Frequency == SF_Mesh);
	//	const FVulkanMeshShader* MeshShader = static_cast<const FVulkanMeshShader*>(Shader);
	//	SetResourcesFromTables(MeshShader);
	//}
	//if (const FVulkanShader* Shader = PendingGfxState->GetCurrentShader(SF_Amplification))
	//{
	//  checkSlow(Shader->Frequency == SF_Amplification);
	//	const FVulkanAmplificationShader* AmplificationShader = static_cast<const FVulkanAmplificationShader*>(Shader);
	//	SetResourcesFromTables(AmplificationShader);
	//}
#endif

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
	//if (const FVulkanShader* Shader = PendingGfxState->GetCurrentShader(SF_Geometry))
	//{
	//	checkSlow(Shader->Frequency == SF_Geometry);
	//	const FVulkanGeometryShader* GeometryShader = static_cast<const FVulkanGeometryShader*>(Shader);
	//	SetResourcesFromTables(GeometryShader);
	//}
#endif
	return true;
}


wgpu::PrimitiveTopology TranslatePrimitiveType(EPrimitiveType Type)
{
	switch (Type)
	{
		case PT_TriangleList :		return wgpu::PrimitiveTopology::TriangleList;
		case PT_TriangleStrip:		return wgpu::PrimitiveTopology::TriangleStrip;
		case PT_LineList:			return wgpu::PrimitiveTopology::LineList;
		case PT_PointList:			return wgpu::PrimitiveTopology::PointList;
		case PT_RectList:			
			unimplemented();
			return wgpu::PrimitiveTopology::Undefined;
		default:
			checkf(false, TEXT("Unknown Primitive type %d"), Type);
			return wgpu::PrimitiveTopology::Undefined;
	}
}


bool FWebGPURHI::PreDraw()
{
	// set any pending UB sub-resources
	if (!CommitGraphicsResourceTables())
	{
		return false;
	}

	if (GDrawMode & 64)
	{
		return false;
	}


	for (int i = 0; i < 2; i++)
	{
//		printf("Bindings: ShaderIndex: %d\n", i);

		static bool bDumped = false;
		FWebGPUShaderSetup* ShaderSetup = (i == 0) ? (FWebGPUShaderSetup*)CurrentPSO->VertexShader : (FWebGPUShaderSetup*)CurrentPSO->PixelShader;

		wgpu::BindGroupDescriptor& Desc = (i == 0) ? CurrentPSO->VertexShader->BGDesc : CurrentPSO->PixelShader->BGDesc;
		TArray<wgpu::BindGroupLayoutEntry>& BGLEntries = (i == 0) ? CurrentPSO->VertexShader->BGLEntries : CurrentPSO->PixelShader->BGLEntries;
		bool bBad = false;
		for (int e = 0; e < Desc.entryCount; e++)
		{
			const wgpu::BindGroupEntry& Entry = Desc.entries[e];
			const wgpu::BindGroupLayoutEntry& BGLEntry = BGLEntries[e];
			//			printf("  Binding: %d, Texture: %p, Buffer: %p, Sampler: %p\n", Entry.binding, Entry.textureView.Get(), Entry.buffer.Get(), Entry.sampler.Get());
			int count = 0;
			if (Entry.textureView.Get()) count++;
			if (Entry.buffer.Get()) count++;
			if (Entry.sampler.Get()) count++;

			if (count != 1) bBad = true;

			if (Entry.textureView.Get() && BGLEntry.texture.sampleType == wgpu::TextureSampleType::Undefined && BGLEntry.storageTexture.format == wgpu::TextureFormat::Undefined) bBad = true;
			if (Entry.buffer.Get() && BGLEntry.buffer.type == wgpu::BufferBindingType::Undefined) bBad = true;
			if (Entry.sampler.Get() && BGLEntry.sampler.type == wgpu::SamplerBindingType::Undefined) bBad = true;
		}


		if (bBad)
		{
			static bool shown=false;
//			if (!shown) DumpShaderInfo(ShaderSetup);
			if (!shown) printf("[%d] Skipping a dra for bad bindings\n", WebGPUGlobals.FrameNum);
			shown = true;
			return false;
		}


		//for (wgpu::BindGroupEntry& Entry : ShaderSetup->BGEntries)
		//{
		//	printf("  Texture: %p, Buffer: %p, Sampler: %p\n", Entry.textureView.Get(), Entry.buffer.Get(), Entry.sampler.Get());

		//	if (!Entry.textureView.Get() && !Entry.buffer.Get() && !Entry.sampler.Get())
		//	{
		//		DumpShaderInfo(ShaderSetup);
		//		printf("Missing binding: Entry.binding: %d\n", Entry.binding);
		//		if (!bDumped)
		//		{
		//			printf("Resources:\n");
		//			for (const FRHIShaderParameterResource& Res : InResourceParameters)
		//			{
		//				uint16 FinalBinding = 0xFFFF;
		//				if (Res.Type == FRHIShaderParameterResource::EType::UniformBuffer)
		//				{
		//					FinalBinding = ShaderSetup->Header.UniformBuffers[Res.Index].ConstantDataOriginalBindingIndex;
		//				}
		//				else
		//				{
		//					FinalBinding = ShaderSetup->Header.Globals[Res.Index].OriginalBindingIndex;
		//				}
		//				printf("  Type: %d, binding: %d, final binding: %d\n", (int)Res.Type, (int)Res.Index, FinalBinding);
		//			}
		//			//for (const FRHIShaderParameterResource& Res : InBindlessParameters)
		//			//{
		//			//	uint16 FinalBinding = 0xFFFF;
		//			//	if (Res.Type == FRHIShaderParameterResource::EType::UniformBuffer)
		//			//	{
		//			//		FinalBinding = ShaderSetup->Header.UniformBuffers[Res.Index].ConstantDataOriginalBindingIndex;
		//			//	}
		//			//	else
		//			//	{
		//			//		FinalBinding = ShaderSetup->Header.Globals[Res.Index].OriginalBindingIndex;
		//			//	}
		//			//	printf("  BindlessType: %d, binding: %d, final binding: %d\n", (int)Res.Type, (int)Res.Index, FinalBinding);
		//			//}
		//		}

		//		bDumped = true;
		//		//			check(0);
		//	}
		//}
	}

	//bool bBad = false;
	//{
	//	if (WebGPUGlobals.FrameNum < 4) printf("Vertex entries:\n");
	//	for (wgpu::BindGroupEntry& Entry : CurrentPSO->VertexShader->BGEntries)
	//	{
	//		if (!Entry.textureView.Get() && !Entry.buffer.Get() && !Entry.sampler.Get()) bBad = true;
	//		if (WebGPUGlobals.FrameNum < 4) printf("  %d: %p / %p / %p\n", Entry.binding, Entry.textureView.Get(), Entry.buffer.Get(), Entry.sampler.Get());
	//	}
	//	if (WebGPUGlobals.FrameNum < 4) printf("Pixel entries:\n");
	//	for (wgpu::BindGroupEntry& Entry : CurrentPSO->PixelShader->BGEntries)
	//	{
	//		if (!Entry.textureView.Get() && !Entry.buffer.Get() && !Entry.sampler.Get()) bBad = true;
	//		if (WebGPUGlobals.FrameNum < 4) printf("  %d: %p / %p / %p\n", Entry.binding, Entry.textureView.Get(), Entry.buffer.Get(), Entry.sampler.Get());
	//	}
	//}

	//if (bBad)
	//{
	//	printf("NO BINDINGS: \nVERTEX:\n%s\n\nPIXEL:\n%s\n", TCHAR_TO_ANSI(*CurrentPSO->VertexShader->OriginalSource),
	//		TCHAR_TO_ANSI(*CurrentPSO->PixelShader->OriginalSource));
	//}

	CurrentPSO->VertexShader->BindGroup = WebGPUGlobals.Device.CreateBindGroup(&CurrentPSO->VertexShader->BGDesc);
	CurrentPSO->PixelShader->BindGroup = WebGPUGlobals.Device.CreateBindGroup(&CurrentPSO->PixelShader->BGDesc);


	wgpu::RenderPipelineDescriptor descriptor{};

	wgpu::PipelineLayoutDescriptor pl{};
	pl.bindGroupLayoutCount = CurrentPSO->BindGroupLayouts.Num();
	pl.bindGroupLayouts = CurrentPSO->BindGroupLayouts.GetData();

	wgpu::ColorTargetState colorTargetState{};
	wgpu::FragmentState fragmentState = CurrentPSO->FragmentState;
	wgpu::DepthStencilState depthStencilState = CurrentPSO->DepthStencilState;
	wgpu::RenderPassDepthStencilAttachment depthStencilAttachment{};

	FWebGPUTexture* Color = ResourceCast(CurrentRPInfo.ColorRenderTargets[0].RenderTarget);
	if (Color)
	{
		colorTargetState.format = Color->Texture.GetFormat();
		colorTargetState.blend = &CurrentPSO->BlendState;
		colorTargetState.writeMask = CurrentPSO->ColorMask;

		fragmentState.targetCount = 1;
		fragmentState.targets = &colorTargetState;
	}
	else
	{
//		printf("NO COLOR IN RNDER PIPELINE\n");
		return false;
	}


	FWebGPUTexture* Depth = ResourceCast(CurrentRPInfo.DepthStencilRenderTarget.DepthStencilTarget);
	if (Depth && Depth->bIsDepthStencil)
	{
		depthStencilState.format = Depth->Texture.GetFormat();
		descriptor.depthStencil = &depthStencilState;
	}

	descriptor.layout = WebGPUGlobals.Device.CreatePipelineLayout(&pl);
	descriptor.vertex = CurrentPSO->VertexState;
	descriptor.fragment = &fragmentState;
	descriptor.primitive = CurrentPSO->RasterizerState;
	descriptor.primitive.topology = TranslatePrimitiveType(CurrentPSO->PrimitiveType);
	wgpu::RenderPipeline Pipeline = WebGPUGlobals.Device.CreateRenderPipeline(&descriptor);

	bool bRet = true;
	if (!(GDrawMode & 128))
	{
		Pass.SetPipeline(Pipeline);
	}
//	else bRet = false;

	if (!(GDrawMode & 256))
	{
		Pass.SetBindGroup(0, CurrentPSO->VertexShader->BindGroup);
	}
	if (!(GDrawMode & 512))
	{
		Pass.SetBindGroup(1, CurrentPSO->PixelShader->BindGroup);
	}
//	else bRet = false;

	return bRet;
}

void FWebGPURHI::RHIDrawPrimitive(uint32 BaseVertexIndex, uint32 NumPrimitives, uint32 NumInstances)
{
	if (GDrawMode & 1)
	{
		return;
	}

	if (*CurrentPSO->VertexShaderCompiled == 0 || *CurrentPSO->FragmentShaderCompiled == 0 || WebGPUGlobals.FrameNum < 5)
	{
		return;
	}

	if (!PreDraw())
	{
		return;
	}

	if (GDrawMode & 16)
	{
		NumPrimitives = 1;
	}

	if (GDrawMode & 32)
	{
		if (NumPrimitives > 4)
		{
			return;
		}
	}

	if (!(WebGPUGlobals.FrameNum % 10000)) printf("[%d] Draw RHIDrawPrimitive, NUmPrims: %u\n", WebGPUGlobals.FrameNum, NumPrimitives);

	int NumVertices = GetVertexCountForPrimitiveCount(NumPrimitives, CurrentPSO->PrimitiveType);

	if (!(GDrawMode & 2)) Pass.Draw(NumVertices);
}

void FWebGPURHI::RHIDrawPrimitiveIndirect(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset)
{
	if (WebGPUGlobals.FrameNum < 2) printf("Draw RHIDrawPrimitiveIndirect\n");

}

void FWebGPURHI::RHIDrawIndexedPrimitive(FRHIBuffer* IndexBufferRHI, int32 BaseVertexIndex, uint32 FirstInstance, uint32 NumVertices, uint32 StartIndex, uint32 NumPrimitives, uint32 NumInstances)
{
	if (!(GDrawMode & 4))
	{
		if (*CurrentPSO->VertexShaderCompiled == 0 || *CurrentPSO->FragmentShaderCompiled == 0)
		{
			return;
		}

		if (GDrawMode & 16)
		{
			NumPrimitives = 1;
		}

		if (GDrawMode & 32)
		{
			if (NumPrimitives > 4)
			{
				return;
			}
		}


		FWebGPUBuffer* IndexBuffer = ResourceCast(IndexBufferRHI);
		wgpu::IndexFormat IndexFormat = IndexBuffer->GetStride() == 4 ? wgpu::IndexFormat::Uint32 : wgpu::IndexFormat::Uint16;

		// @todo webgpu: get prim type
		int NumIndices = GetVertexCountForPrimitiveCount(NumPrimitives, CurrentPSO->PrimitiveType);

		if (!PreDraw())
		{
			return;
		}

		if (!(WebGPUGlobals.FrameNum % 10000)) printf("[%d] Draw RHIDrawIndexedPrimitive, %d indices, index size: %u, instances: %u, first instance: %u, basevertex: %d\n", WebGPUGlobals.FrameNum, NumIndices,
			IndexBuffer->GetStride(), NumInstances, FirstInstance, BaseVertexIndex);

		Pass.SetIndexBuffer(IndexBuffer->GetBufferForRead(), IndexFormat, 0);
		if (!(GDrawMode & 8)) Pass.DrawIndexed(NumIndices, NumInstances, StartIndex, BaseVertexIndex, FirstInstance);
	}
}

void FWebGPURHI::RHIDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBuffer, FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset)
{
	printf("Draw RHIDrawIndexedPrimitiveIndirect\n");

}

void FWebGPURHI::RHIMultiDrawIndexedPrimitiveIndirect(FRHIBuffer* IndexBuffer, FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset, FRHIBuffer* CountBuffer, uint32 CountBufferOffset, uint32 MaxDrawArguments)
{
	printf("Draw RHIMultiDrawIndexedPrimitiveIndirect\n");

}

void FWebGPURHI::RHISetStreamSource(uint32 StreamIndex, FRHIBuffer* VertexBufferRHI, uint32 Offset)
{
	if (!CurrentPSO || !CurrentPSO->VertexDecl.GetReference())
	{
		printf("null BSS or VertexDecl??");
		return;
	}

	FWebGPUBuffer* VertexBuffer = ResourceCast(VertexBufferRHI);
	Pass.SetVertexBuffer(StreamIndex, VertexBuffer ? VertexBuffer->GetBufferForRead() : nullptr, Offset);
}




