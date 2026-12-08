// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "Math/UnrealMath.h"
#include "RHIUniformBufferDataShared.h"
#include "RHICoreBufferInitializer.h"
#include "ShaderParameterStruct.h"
#include "HAL/LowLevelMemStats.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

FWebGPUBuffer::FWebGPUBuffer(FRHIBufferDesc const& Desc, FRHIResourceCreateInfo* Info)
	: FRHIBuffer(FRHIBufferCreateDesc::Create(Info->DebugName, Desc))
//, DebugName(FString::Printf(TEXT("RawBuffer U:%d S:%d"), (int)Desc.Usage, Desc.Size))
	, DebugName(Info->DebugName)
	, LockedPointer(nullptr)
{
	
	Current = 0;
	FMemory::Memzero(Buffers);

	Num = 1;
	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::Volatile))
	{
		Num = 4;
	}
	else if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::Dynamic))
	{
		Num = 2;
	}

	BufferDesc.usage = wgpu::BufferUsage::None;
	BufferDesc.size = Align(Desc.Size, 4);
	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::VertexBuffer))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Vertex;
	}
	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::IndexBuffer))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Index;
	}
	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::ShaderResource))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Storage;
	}
	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::UniformBuffer))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Uniform;
	}

	
	if (BufferDesc.usage == wgpu::BufferUsage::None)
	{
		printf("-->Made a buffer: usage: %x\n", (int)Desc.Usage);
	}
	
//	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags.))
	{
		BufferDesc.usage |= wgpu::BufferUsage::CopyDst;
	}
	BufferDesc.mappedAtCreation = false;
	BufferDesc.label = DebugName.Get();

//	Buffer = nullptr;
//	if (!IsInRenderingThread())
//	{
//		ENQUEUE_RENDER_COMMAND(FWebGPUBuffer)(
//			[this, BufferDesc](FRHICommandListImmediate& RHICmdList)
//			{
//				this->Buffer = WebGPUGlobals.Device.CreateBuffer(&BufferDesc);
//			});
//	}
//	else
//	{
//	}
	
//	printf("CREATING: %s\n", DebugName.Get());

//	printf("1BUFFER POINTER: %p\n", Buffer.GetMappedRange());
//	printf("2BUFFER POINTER: %p\n", Buffer.GetMappedRange());
	
	// make sure one is created in case of write only buffers
	GetBufferForWrite();
}


FWebGPUBuffer::FWebGPUBuffer(const FRHIBufferCreateDesc& CreateDesc)
	: FRHIBuffer(CreateDesc)
	, DebugName(CreateDesc.DebugName)
	, LockedPointer(nullptr)
{
	Current = 0;
	FMemory::Memzero(Buffers);

	Num = 1;
	if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::Volatile))
	{
		Num = 4;
	}
	else if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::Dynamic))
	{
		Num = 2;
	}

	BufferDesc.usage = wgpu::BufferUsage::None;
	BufferDesc.size = Align(CreateDesc.Size, 4);
	if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::VertexBuffer))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Vertex;
	}
	if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::IndexBuffer))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Index;
	}
	if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::ShaderResource))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Storage;
	}
	if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::UniformBuffer))
	{
		BufferDesc.usage |= wgpu::BufferUsage::Uniform;
	}


	if (BufferDesc.usage == wgpu::BufferUsage::None)
	{
		printf("-->Made a buffer: usage: %x\n", (int)CreateDesc.Usage);
	}

	//	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags.))
	{
		BufferDesc.usage |= wgpu::BufferUsage::CopyDst;
	}
	BufferDesc.mappedAtCreation = false;
	BufferDesc.label = DebugName.Get();

	GetBufferForWrite();
}


FWebGPUBuffer::~FWebGPUBuffer()
{
//	printf("DESTROYING: %s\n", DebugName.Get());
	for (int i=0;i<Num;i++)
	{
		WebGPUGlobals.BuffersToDelete[WebGPUGlobals.FrameNum & 3].Add(Buffers[i]);
	}
//	Texture.Destroy();
}

wgpu::Buffer FWebGPUBuffer::GetBufferForRead()
{
	if (Buffers[Current] == nullptr)
	{
		printf("Using unwritten buffer %s : %d/%d (this: %p)\n", DebugName.Get(), Current, Num, this);
	}
	check(Buffers[Current] != nullptr);
	return Buffers[Current];
}

wgpu::Buffer FWebGPUBuffer::GetBufferForWrite()
{
	Current = (Current + 1) % Num;
	if (Buffers[Current] == nullptr)
	{
		Buffers[Current] = WebGPUGlobals.Device.CreateBuffer(&BufferDesc);
	}
	return Buffers[Current];
}


void* FWebGPUBuffer::Lock(uint32 Size, uint32 Offset, EResourceLockMode LockMode)
{
	void* Ptr = nullptr;//Buffer.GetMappedRange(Offset, Size);
	if (Ptr != nullptr)
	{
		return Ptr;
	}
	
	// @todo webgpu dunno how to manage offset
	LockedSize = Align(Size, 4);
	LockedPointer = FMemory::Malloc(LockedSize);
	return (uint8*)LockedPointer + Offset;
}

void FWebGPUBuffer::Unlock()
{
	if (LockedPointer == nullptr)
	{
		GetBufferForWrite().Unmap();
	}
	else
	{
		WebGPUGlobals.Queue.WriteBuffer(GetBufferForWrite(), 0, LockedPointer, LockedSize);
		FMemory::Free(LockedPointer);
	}
}

FWebGPUUniformBuffer::FWebGPUUniformBuffer(const void* Contents, const FRHIUniformBufferLayout* Layout, EUniformBufferUsage Usage, EUniformBufferValidation Validation)
	: FRHIUniformBuffer(Layout)
	, DebugName(*Layout->Name)
{
	wgpu::BufferDescriptor BufferDesc = {};
	BufferDesc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::Uniform;
	BufferDesc.size = GetSize();
	BufferDesc.mappedAtCreation = false;
	BufferDesc.label = DebugName.Get();


	// Verify the correctness of our thought pattern how the resources are delivered
//	- If we have at least one resource, we also expect ResourceOffset to have an offset
//	- Meaning, there is always a uniform buffer with a size specified larged than 0 bytes
	check(Layout->Resources.Num() > 0 || Layout->ConstantBufferSize > 0);
	const uint32 NumResources = Layout->Resources.Num();

	if (NumResources > 0)
	{
		// Transfer the resource table to an internal resource-array
		ResourceTable.Empty(NumResources);
		ResourceTable.AddZeroed(NumResources);
	}

	Buffer = nullptr;
	if (!IsInRenderingThread())
	{
		ENQUEUE_RENDER_COMMAND(FWebGPUUniformBuffer)(
			[this, BufferDesc, Contents, Validation](FRHICommandListImmediate& RHICmdList)
			{
				Buffer = WebGPUGlobals.Device.CreateBuffer(&BufferDesc);

				if (Contents)
				{
					Update(nullptr, Contents, Validation);
				}
			});
	}
	else
	{
		Buffer = WebGPUGlobals.Device.CreateBuffer(&BufferDesc);

		if (Contents)
		{
			Update(nullptr, Contents, Validation);
		}
	}
	
//	printf("--> Created UB %s %p\n", DebugName.Get(), this);
}

FWebGPUUniformBuffer::~FWebGPUUniformBuffer()
{
//	printf("--> Destrpyu queued UB %s %p\n", DebugName.Get(), this);
	WebGPUGlobals.BuffersToDelete[WebGPUGlobals.FrameNum & 3].Add(Buffer);

	for (int i = 0; i < UE_ARRAY_COUNT(WebGPUGlobals.BoundUniformBuffers); i++)
	{
		for (int j = 0; j < UE_ARRAY_COUNT(WebGPUGlobals.BoundUniformBuffers[i]); j++)
		{
			if (WebGPUGlobals.BoundUniformBuffers[i][j] == this)
			{
				WebGPUGlobals.BoundUniformBuffers[i][j] = nullptr;
//				printf("  -->   Removed from slot [%d][%d]\n", i, j);
			}
		}
	}

}


static void UpdateUniformBufferHelper(FWebGPUUniformBuffer* UniformBuffer, const void* Data, bool bUpdateConstants = true)
{
	//FVulkanCmdBuffer* CmdBuffer = Context.GetCommandBufferManager()->GetActiveCmdBufferDirect();

	//FVulkanDevice* Device = Context.GetDevice();
	const int32 DataSize = UniformBuffer->GetLayout().ConstantBufferSize;

	auto CopyUniformBufferData = [&](void* DestinationData, const void* SourceData) {

		if (bUpdateConstants)
		{
			// Update constants as the data is copied
//			UpdateUniformBufferConstants(Device, DestinationData, SourceData, VulkanUniformBuffer->GetLayoutPtr());
			UE::RHICore::UpdateUniformBufferConstants(DestinationData, SourceData, *UniformBuffer->GetLayoutPtr(), false /*bindless*/);
		}
		else
		{
			// Don't touch constant, copy the data as-is
			FMemory::Memcpy(DestinationData, SourceData, DataSize);
		}
		};

	//if (UseRingBuffer(VulkanUniformBuffer->Usage))
	//{
	//	FVulkanUniformBufferUploader* UniformBufferUploader = Context.GetUniformBufferUploader();
	//	const VkDeviceSize UBOffsetAlignment = Device->GetLimits().minUniformBufferOffsetAlignment;
	//	const VulkanRHI::FVulkanAllocation& RingBufferAllocation = UniformBufferUploader->GetCPUBufferAllocation();
	//	uint64 RingBufferOffset = UniformBufferUploader->AllocateMemory(DataSize, UBOffsetAlignment, CmdBuffer);

	//	VulkanUniformBuffer->Allocation.Init(
	//		VulkanRHI::EVulkanAllocationEmpty,
	//		VulkanRHI::EVulkanAllocationMetaUnknown,
	//		RingBufferAllocation.VulkanHandle,
	//		DataSize,
	//		RingBufferOffset,
	//		RingBufferAllocation.AllocatorIndex,
	//		RingBufferAllocation.AllocationIndex,
	//		RingBufferAllocation.HandleId);

	//	uint8* UploadLocation = UniformBufferUploader->GetCPUMappedPointer() + RingBufferOffset;
	//	CopyUniformBufferData(UploadLocation, Data);
	//}
	//else
	{
//		check(CmdBuffer->IsOutsideRenderPass());

//		VulkanRHI::FTempFrameAllocationBuffer::FTempAllocInfo LockInfo;
//		Context.GetTempFrameAllocationBuffer().Alloc(DataSize, 16, LockInfo);
	//	CopyUniformBufferData(LockInfo.Data, Data);

		//VkBufferCopy Region;
		//Region.size = DataSize;
		//Region.srcOffset = LockInfo.CurrentOffset + LockInfo.Allocation.Offset;
		//Region.dstOffset = VulkanUniformBuffer->GetOffset();
		//VkBuffer UBBuffer = VulkanUniformBuffer->Allocation.GetBufferHandle();
		//VkBuffer LockHandle = LockInfo.Allocation.GetBufferHandle();

		//VulkanRHI::vkCmdCopyBuffer(CmdBuffer->GetHandle(), LockHandle, UBBuffer, 1, &Region);

		if (DataSize > 0)
		{
			WebGPUGlobals.Queue.WriteBuffer(UniformBuffer->Buffer, 0, Data, DataSize);
		}
	}
};

void FWebGPUUniformBuffer::UpdateResourceTable(const FRHIUniformBufferLayout& InLayout, const void* Contents, int32 NumResources)
{
	checkf(ResourceTable.Num() == NumResources, TEXT("Mismatch: %d != %d"), ResourceTable.Num(), NumResources);

//	if (WebGPUGlobals.FrameNum == 5) printf("Updating UniformBuffer '%s':\n", DebugName.Get());
	for (int32 Index = 0; Index < NumResources; ++Index)
	{
		const auto Parameter = InLayout.Resources[Index];
		ResourceTable[Index] = GetShaderParameterResourceRHI(Contents, Parameter.MemberOffset, Parameter.MemberType);
//		if (WebGPUGlobals.FrameNum == 5) printf("  [%d]: %p: type %d\n", Index, ResourceTable[Index].GetReference(), (int)ResourceTable[Index]->GetType());
	}
}

void FWebGPUUniformBuffer::Update(FRHICommandListBase* RHICmdList, const void* Contents, EUniformBufferValidation Validation)
{
	const FRHIUniformBufferLayout& BufferLayout = GetLayout();
	const int32 ConstantBufferSize = BufferLayout.ConstantBufferSize;
	const int32 NumResources = BufferLayout.Resources.Num();

//	if (WebGPUGlobals.FrameNum == 5) printf("FWebGPUUniformBuffer::Update %d resources, constants size: %d, buffer size: %d\n", NumResources, ConstantBufferSize, (int)GetSize());
	if (ConstantBufferSize > 0)
	{
		UpdateUniformBufferHelper(this, Contents);
	}

	if (NumResources > 0)
	{
		UpdateResourceTable(BufferLayout, Contents, NumResources);
	}
}



FUniformBufferRHIRef FWebGPURHI::RHICreateUniformBuffer(const void* Contents, const FRHIUniformBufferLayout* Layout, EUniformBufferUsage Usage, EUniformBufferValidation Validation)
{
	//printf("CREATING UNIFORM BUFFER: HASH: 0x%x\n", Layout->GetHash());
	FWebGPUUniformBuffer* Buffer = new FWebGPUUniformBuffer(Contents, Layout, Usage, Validation);
//	if (WebGPUGlobals.FrameNum < 2) printf("%p) Creating UniformBuffer: %s Layout: size: %d, NUmResources: %d/%d,  UniformVIew: %d\n", Buffer, TCHAR_TO_ANSI(*Layout->Name), Layout->ConstantBufferSize, Buffer->GetResourceTable().Num(), Layout->Resources.Num(), Layout->bUniformView);
	return Buffer;
}

void FWebGPURHI::RHIUpdateUniformBuffer(FRHICommandListBase& RHICmdList, FRHIUniformBuffer* UniformBufferRHI, const void* Contents)
{
	FWebGPUUniformBuffer* UniformBuffer = ResourceCast(UniformBufferRHI);
	if (!IsInRenderingThread())
	{
		UE_FORCE_CRASH();
		printf("Upading in wrong thread [%u] - %s\n", FPlatformTLS::GetCurrentThreadId(), UniformBuffer->DebugName.Get());
		return;
//		RHICmdList.EnqueueLambda([UniformBuffer, Contents](FRHICommandListBase& RHICmdList)
//		{
//			UniformBuffer->Update(&RHICmdList, Contents, EUniformBufferValidation::ValidateResources);
//		});
		
	}
	else
	{
		UniformBuffer->Update(&RHICmdList, Contents, EUniformBufferValidation::ValidateResources);
	}
}

FBufferRHIRef FWebGPURHI::RHICreateBuffer(FRHICommandListBase& RHICmdList, FRHIBufferDesc const& Desc, ERHIAccess ResourceState, FRHIResourceCreateInfo& CreateInfo)
{
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateInfo.OwnerName, ELLMTagSet::Assets); 
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateInfo.GetTraceClassName(), ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_SCOPE_ASSET_FNAME(CreateInfo.DebugName, CreateInfo.GetTraceClassName(), CreateInfo.OwnerName);

	FWebGPUBuffer* Buffer = new FWebGPUBuffer(Desc, &CreateInfo);
	if(CreateInfo.ResourceArray)
	{
		void* Ptr = Buffer->Lock(Desc.Size, 0, EResourceLockMode::RLM_WriteOnly);
		FMemory::Memcpy(Ptr, CreateInfo.ResourceArray->GetResourceData(), Desc.Size);
		Buffer->Unlock();
		
		CreateInfo.ResourceArray->Discard();
	}
	return Buffer;
}

FRHIBufferInitializer FWebGPURHI::RHICreateBufferInitializer(FRHICommandListBase& RHICmdList, const FRHIBufferCreateDesc& CreateDesc)
{
	printf("RHICreateBufferInitializer: Size=%u, DebugName=%s, InitAction=%u\n", CreateDesc.Size, TCHAR_TO_UTF8(CreateDesc.DebugName), (uint32)CreateDesc.InitAction);
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateDesc.OwnerName, ELLMTagSet::Assets);
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateDesc.GetTraceClassName(), ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_SCOPE_ASSET_FNAME(CreateDesc.DebugName, CreateDesc.GetTraceClassName(), CreateDesc.OwnerName);

	FRHIResourceCreateInfo Info(CreateDesc.DebugName);
	FWebGPUBuffer* Buffer = new FWebGPUBuffer(CreateDesc);

	if (CreateDesc.IsNull() || CreateDesc.InitAction == ERHIBufferInitAction::Default)
	{
		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	}

	if (CreateDesc.InitAction == ERHIBufferInitAction::Zeroed)
	{
		void* WritableData = Buffer->Lock(CreateDesc.Size, 0, EResourceLockMode::RLM_WriteOnly);
		FMemory::Memzero(WritableData, CreateDesc.Size);
		Buffer->Unlock();
		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	}
	
	if (CreateDesc.InitAction == ERHIBufferInitAction::ResourceArray)
	{
		void* WritableData = Buffer->Lock(CreateDesc.InitialData->GetResourceDataSize(), 0, EResourceLockMode::RLM_WriteOnly);
		check(CreateDesc.InitialData);
		FMemory::Memcpy(WritableData, CreateDesc.InitialData->GetResourceData(), CreateDesc.InitialData->GetResourceDataSize());
		CreateDesc.InitialData->Discard();
		Buffer->Unlock();
		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	}

	if (CreateDesc.InitAction == ERHIBufferInitAction::Initializer)
	{
		void* WritableData = Buffer->Lock(CreateDesc.Size, 0, EResourceLockMode::RLM_WriteOnly);
		return UE::RHICore::FCustomBufferInitializer(RHICmdList, Buffer, WritableData, CreateDesc.Size,
		[Buffer = TRefCountPtr<FWebGPUBuffer>(Buffer)](FRHICommandListBase& RHICmdList) mutable
		{
			Buffer->Unlock();
			return TRefCountPtr<FRHIBuffer>(MoveTemp(Buffer));
		});
	}

	return UE::RHICore::HandleUnknownBufferInitializerInitAction(RHICmdList, CreateDesc);
}

void* FWebGPURHI::LockBuffer_BottomOfPipe(FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI, uint32 Offset, uint32 SizeRHI, EResourceLockMode LockMode)
{
	FWebGPUBuffer* Buffer = ResourceCast(BufferRHI);
	
	return Buffer->Lock(SizeRHI, Offset, LockMode);
}

void FWebGPURHI::UnlockBuffer_BottomOfPipe(FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI)
{
	FWebGPUBuffer* Buffer = ResourceCast(BufferRHI);
	
	return Buffer->Unlock();
}


FWebGPUShaderResourceView::FWebGPUShaderResourceView(FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
	: FRHIShaderResourceView(Resource, ViewDesc)
{
	//RHICmdList.EnqueueLambda([this](FRHICommandListBase&)
	//	{
//	LinkHead(GetBaseResource()->LinkedViews);
			//UpdateView();
		//});

	if (IsBuffer())
	{
//		FWebGPUBuffer* Original = ResourceCast(GetBuffer());
//		Buffer = Original->GetBufferForRead();
	}
	else
	{
//		FWebGPUTexture* Original = ResourceCast(GetTexture());
//		TextureView = Original->TextureView;
		//wgpu::TextureDescriptor TexDesc{};
		//TexDesc.label = nullptr;// InDesc.DebugName;
		//TexDesc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
		//}
		//TexDesc.dimension = bIs3DTexture ? wgpu::TextureDimension::e3D : wgpu::TextureDimension::e2D;
		//TexDesc.size = { Size.X, Size.Y, Size.Z };
		//TexDesc.format = (wgpu::TextureFormat)GPixelFormats[InDesc.Format].PlatformFormat;
		//TexDesc.mipLevelCount = InDesc.NumMips;
		//TexDesc.sampleCount = InDesc.NumSamples;
		//// huh?
		//TexDesc.viewFormatCount = 0;
		//TexDesc.viewFormats = nullptr;

		//Texture = WebGPUGlobals.Device.CreateTexture(&TexDesc);

		//wgpu::TextureViewDescriptor ViewDesc;
		//ViewDesc.label = TexDesc.label;
		//ViewDesc.format = TexDesc.format;
		//switch (InDesc.Dimension)
		//{
		//default: checkNoEntry();
		//case ETextureDimension::Texture2D:			ViewDesc.dimension = wgpu::TextureViewDimension::e2D;			break;
		//case ETextureDimension::Texture2DArray:		ViewDesc.dimension = wgpu::TextureViewDimension::e2DArray;		break;
		//case ETextureDimension::Texture3D:			ViewDesc.dimension = wgpu::TextureViewDimension::e3D;			break;
		//case ETextureDimension::TextureCube:		ViewDesc.dimension = wgpu::TextureViewDimension::Cube;			break;
		//case ETextureDimension::TextureCubeArray:	ViewDesc.dimension = wgpu::TextureViewDimension::CubeArray;	break;
		//}
		//ViewDesc.baseMipLevel = 0;
		//ViewDesc.mipLevelCount = TexDesc.mipLevelCount;
		//ViewDesc.baseArrayLayer = 0;
		//ViewDesc.arrayLayerCount = InDesc.ArraySize;
		//// this is used to have depth only or stencil only
		//ViewDesc.aspect = wgpu::TextureAspect::All;

		//TextureView = Texture.CreateView(&ViewDesc);
		//TextureViewDimension = ViewDesc.dimension;
	}
}

FWebGPUShaderResourceView::~FWebGPUShaderResourceView()
{

}

wgpu::Buffer FWebGPUShaderResourceView::GetActiveBuffer()
{
	if (IsBuffer())
	{
		FWebGPUBuffer* Original = ResourceCast(GetBuffer());
		check(Original);
		return Original->GetBufferForRead();
	}
	check(0);
	return nullptr;
}

wgpu::TextureView FWebGPUShaderResourceView::GetActiveTexture()
{
	if (!IsBuffer())
	{
		FWebGPUTexture* Original = ResourceCast(GetTexture());
		return Original->TextureView;
	}
	check(0);
	return nullptr;
}


FShaderResourceViewRHIRef FWebGPURHI::RHICreateShaderResourceView(class FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
{
	return new FWebGPUShaderResourceView(Resource, ViewDesc);
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS