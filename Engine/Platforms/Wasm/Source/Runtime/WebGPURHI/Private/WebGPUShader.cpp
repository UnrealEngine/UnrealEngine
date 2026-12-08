// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "Serialization/MemoryReader.h"
#include "RHICoreShader.h"

extern void SetBinding(FWebGPUShaderSetup* Shader, int BindingIndex, wgpu::TextureView Texture);
extern void SetBinding(FWebGPUShaderSetup* Shader, int BindingIndex, wgpu::Sampler Sampler);
extern void SetBinding(FWebGPUShaderSetup* Shader, int BindingIndex, wgpu::Buffer Buffer, uint64 BufferSize, uint64 BufferOffset);


static wgpu::VertexFormat GVertexTypes[] =
{
	wgpu::VertexFormat(0),		//	VET_None,
	wgpu::VertexFormat::Float32,		//	VET_Float1,
	wgpu::VertexFormat::Float32x2,		//	VET_Float2,
	wgpu::VertexFormat::Float32x3,		//	VET_Float3,
	wgpu::VertexFormat::Float32x4,		//	VET_Float4,
	wgpu::VertexFormat::Snorm8x4,		//	VET_PackedNormal,	// FPackedNormal
	wgpu::VertexFormat::Uint8x4,		//	VET_UByte4,
	wgpu::VertexFormat::Unorm8x4,		//	VET_UByte4N,
	wgpu::VertexFormat::Unorm8x4,		//	VET_Color,
	wgpu::VertexFormat::Sint16x2,		//	VET_Short2,
	wgpu::VertexFormat::Sint16x4,		//	VET_Short4,
	wgpu::VertexFormat::Snorm16x2,		//	VET_Short2N,		// 16 bit word normalized to (value/32767.0,value/32767.0,0,0,1)
	wgpu::VertexFormat::Float16x2,		//	VET_Half2,			// 16 bit float using 1 bit sign, 5 bit exponent, 10 bit mantissa
	wgpu::VertexFormat::Float16x4,		//	VET_Half4,
	wgpu::VertexFormat::Snorm16x4,		//	VET_Short4N,		// 4 X 16 bit word, normalized
	wgpu::VertexFormat::Uint16x2,		//	VET_UShort2,
	wgpu::VertexFormat::Uint16x4,		//	VET_UShort4,
	wgpu::VertexFormat::Unorm16x2,		//	VET_UShort2N,		// 16 bit word normalized to (value/65535.0,value/65535.0,0,0,1)
	wgpu::VertexFormat::Unorm16x4,		//	VET_UShort4N,		// 4 X 16 bit word unsigned, normalized
	wgpu::VertexFormat::Unorm10_10_10_2,//	VET_URGB10A2N,		// 10 bit r, g, b and 2 bit a normalized to (...
	wgpu::VertexFormat::Uint32,			//	VET_UInt,
};

static_assert(UE_ARRAY_COUNT(GVertexTypes) == (int)VET_MAX, "GVertexTypes needs to be updated!");

// thjis is just for validation, could be deleted
static uint8 GVertexTypeSizes[] =
{
	0,
	4,		//	VET_Float1,
	8,		//	VET_Float2,
	12,		//	VET_Float3,
	16,		//	VET_Float4,
	4,		//	VET_PackedNormal,	// FPackedNormal
	4,		//	VET_UByte4,
	4,		//	VET_UByte4N,
	4,		//	VET_Color,
	4,		//	VET_Short2,
	8,		//	VET_Short4,
	16,		//	VET_Short2N,		// 16 bit word normalized to (value/32767.0,value/32767.0,0,0,1)
	4,		//	VET_Half2,			// 16 bit float using 1 bit sign, 5 bit exponent, 10 bit mantissa
	8,		//	VET_Half4,
	8,		//	VET_Short4N,		// 4 X 16 bit word, normalized
	4,		//	VET_UShort2,
	8,		//	VET_UShort4,
	4,		//	VET_UShort2N,		// 16 bit word normalized to (value/65535.0,value/65535.0,0,0,1)
	8,		//	VET_UShort4N,		// 4 X 16 bit word unsigned, normalized
	4,		//	VET_URGB10A2N,		// 10 bit r, g, b and 2 bit a normalized to (...
	4,		//	VET_UInt,
};

FWebGPUVertexDeclaration::FWebGPUVertexDeclaration(const FVertexDeclarationElementList& Elements)
{
	TArray<int> B;
	B.AddZeroed(16);
	int NumBuffers = 0;
	int MaxBuffer = -1;
	for (const FVertexElement& Element : Elements)
	{
		if (B[Element.StreamIndex] == 0)
		{
			B[Element.StreamIndex] = 1;
			NumBuffers++;
			MaxBuffer = FMath::Max<int>(MaxBuffer, Element.StreamIndex);
		}
	}

	check(NumBuffers == MaxBuffer + 1);

	Layouts.AddZeroed(NumBuffers);
	LayoutAttributes.AddZeroed(NumBuffers);
	for (const FVertexElement& Element : Elements)
	{		
		wgpu::VertexAttribute* Attr = new(LayoutAttributes[Element.StreamIndex])wgpu::VertexAttribute;
		check(Element.StreamIndex < MaxVertexElementCount);
		Attr->format = GVertexTypes[(int)Element.Type];
		Attr->offset = Element.Offset;
		Attr->shaderLocation = Element.AttributeIndex;

		Layouts[Element.StreamIndex].arrayStride = Element.Stride;
		Layouts[Element.StreamIndex].stepMode = Element.bUseInstanceIndex ? wgpu::VertexStepMode::Instance : wgpu::VertexStepMode::Vertex;
		Layouts[Element.StreamIndex].attributes = LayoutAttributes[Element.StreamIndex].GetData();
		Layouts[Element.StreamIndex].attributeCount = LayoutAttributes[Element.StreamIndex].Num();
	}
}

FWebGPUVertexDeclaration::~FWebGPUVertexDeclaration()
{
	
}

struct FShaderUSerData
{
	int* bIsCompuled;

};

template<typename BaseResourceType, int32 ShaderType, wgpu::ShaderStage Visibility>
TWebGPUBaseShader<BaseResourceType, ShaderType, Visibility>::TWebGPUBaseShader(TArrayView<const uint8> Code)
{
	FMemoryReaderView Ar(Code, true);
	Ar << Header;
	this->SerializeShaderResourceTable(Ar);
	BackupSRT = this->ShaderResourceTable;

	uint32 WgslCodeSizeBytes;
	Ar << WgslCodeSizeBytes;

	UE::RHICore::InitStaticUniformBufferSlots(this);

	CompilingCode = (char*)FMemory::Malloc(WgslCodeSizeBytes + 1);
	FMemory::Memcpy(CompilingCode, &Code[Ar.Tell()], WgslCodeSizeBytes);
	Ar.Seek(Ar.Tell() + WgslCodeSizeBytes);

	CompilingCode[WgslCodeSizeBytes] = 0;

	OriginalSource = CompilingCode;
	Ar << this->HlslSource;

	int NumEntries = Header.Bindings.Num();
	BGLEntries.AddDefaulted(NumEntries);
	BGEntries.AddDefaulted(NumEntries);

	TMap<int, wgpu::TextureViewDimension> BindingDimensions;
	int TextureIndex = 0;
	while (TextureIndex >= 0)
	{
		TextureIndex = OriginalSource.Find(TEXT("texture_"), 8, ESearchCase::CaseSensitive, ESearchDir::FromStart, TextureIndex);
		if (TextureIndex >= 0)
		{
			wgpu::TextureViewDimension Dim = wgpu::TextureViewDimension::e2D;
			TextureIndex += 8; // skip over the texture_ portion, to get the type
			if (FCString::Strncmp(*OriginalSource + TextureIndex, TEXT("cube"), 4) == 0)
			{
				Dim = wgpu::TextureViewDimension::Cube;
			}
			else if (FCString::Strncmp(*OriginalSource + TextureIndex, TEXT("3d"), 2) == 0)
			{
				Dim = wgpu::TextureViewDimension::e3D;
			}

			int BindingIndex = OriginalSource.Find(TEXT("@binding("), 9, ESearchCase::CaseSensitive, ESearchDir::FromEnd, TextureIndex);
			int Binding = FCString::Atoi(*OriginalSource + BindingIndex + 9);
			
			BindingDimensions.Add(Binding, Dim);
		}
		
	}
	
	for (int Index = 0; Index < NumEntries; Index++)
	{
		FWebGPUShaderHeader::FBindingInfo& Info = Header.Bindings[Index];
		wgpu::BindGroupLayoutEntry& BGLEntry = BGLEntries[Index];

		BGLEntry.binding = Index;
		BGLEntry.visibility = Visibility;
		switch (Info.DescriptorType)
		{
		case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER://EWebGPUBindingType::EType::UniformBuffer:
			BGLEntry.buffer.type = wgpu::BufferBindingType::Uniform;
			// @todo webgpu: check these params
			BGLEntry.buffer.hasDynamicOffset = false;
			BGLEntry.buffer.minBindingSize = false;
			break;
		case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER://EWebGPUBindingType::EType::StorageBuffer:
			// @todo webgpu: how to get storage vs readonlystorage?
			BGLEntry.buffer.type = Visibility == wgpu::ShaderStage::Vertex ? wgpu::BufferBindingType::ReadOnlyStorage : wgpu::BufferBindingType::Storage;
			// @todo webgpu: check these params
			BGLEntry.buffer.hasDynamicOffset = false;
			BGLEntry.buffer.minBindingSize = false;
			break;
		case VK_DESCRIPTOR_TYPE_SAMPLER://EWebGPUBindingType::EType::Sampler:
			BGLEntry.sampler.type = wgpu::SamplerBindingType::NonFiltering;
			break;
		case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE://EWebGPUBindingType::EType::Image:
			// @todo webgpu: fix type
			BGLEntry.texture.sampleType = wgpu::TextureSampleType::UnfilterableFloat;
			BGLEntry.texture.viewDimension = BindingDimensions[Index];
			BGLEntry.texture.multisampled = false;
			break;
		case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE://EWebGPUBindingType::EType::StorageImage:
			BGLEntry.storageTexture.access = wgpu::StorageTextureAccess::ReadWrite;// Visibility == wgpu::ShaderStage::Vertex ? wgpu::StorageTextureAccess::ReadOnly : wgpu::StorageTextureAccess::ReadWrite;
			// @todo webgpu: fix format and dimension
			BGLEntry.storageTexture.format = wgpu::TextureFormat::RGBA8Uint;
			BGLEntry.storageTexture.viewDimension = wgpu::TextureViewDimension::e2D;
			break;
		default:
			printf("UNKNOWN GLOBAL TYPE %d\n", (int)Info.DescriptorType);
			checkf(0, TEXT("Unknown global type: %d"), (int)Info.DescriptorType);
			break;
		}

		wgpu::BindGroupEntry& BGEntry = BGEntries[Index];
		BGEntry.binding = BGLEntry.binding;
	}

	//int MaxSize = 0;
	//for (FWebGPUShaderHeader::FPackedGlobalInfo& Info : Header.PackedGlobals)
	//{
	//	MaxSize += Info.ConstantDataSizeInFloats * 4;
	//}

	GlobalParametersCache.AddZeroed(Header.PackedGlobalsSize);

	//BGLEntries.SetNum(Index);
	//BGEntries.SetNum(Index);


#if 0//WEBGPU_ENABLE_BINDING_DEBUG_NAMES
	extern void DumpShaderInfo(FWebGPUShaderSetup* ShaderSetup);
	DumpShaderInfo(this); 
#endif

	wgpu::ShaderSourceWGSL ShaderDesc{};
	ShaderDesc.code = CompilingCode;

	wgpu::ShaderModuleDescriptor Descriptor{};
	Descriptor.nextInChain = &ShaderDesc;
	ShaderModule = WebGPUGlobals.Device.CreateShaderModule(&Descriptor);
	ShaderModule.GetCompilationInfo(wgpu::CallbackMode::WaitAnyOnly, 
	[](wgpu::CompilationInfoRequestStatus status, const wgpu::CompilationInfo* info, void* UserData) 
	{
		TWebGPUBaseShader<BaseResourceType, ShaderType, Visibility>* This = (TWebGPUBaseShader<BaseResourceType, ShaderType, Visibility>*)UserData;
		FMemory::Free(This->CompilingCode);

		printf("Shader compile result: %d\n", (int)status);
		for (int i = 0; i < info->messageCount; i++)
		{
			printf("Shader compile result: %s\n", info->messages[i].message.data);
			printf("Source: %s\n", TCHAR_TO_ANSI(*This->OriginalSource));
		}
		check(status == wgpu::CompilationInfoRequestStatus::Success);
		if (info->messageCount == 0)
		{
			This->bIsCompiled = true;
		}
	},
	(void*)this
	);
}

/** Destructor */
template<typename BaseResourceType, int32 ShaderType, wgpu::ShaderStage Visibility>
TWebGPUBaseShader<BaseResourceType, ShaderType, Visibility>::~TWebGPUBaseShader()
{
	
}

FVertexDeclarationRHIRef FWebGPURHI::RHICreateVertexDeclaration(const FVertexDeclarationElementList& Elements)
{
	return new FWebGPUVertexDeclaration(Elements);
}

FPixelShaderRHIRef FWebGPURHI::RHICreatePixelShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	return new FWebGPUPixelShader(CreateShaderDesc.Code);
}

FVertexShaderRHIRef FWebGPURHI::RHICreateVertexShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	return new FWebGPUVertexShader(CreateShaderDesc.Code);
}

FGeometryShaderRHIRef FWebGPURHI::RHICreateGeometryShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	return new FWebGPUGeometryShader(CreateShaderDesc.Code);
}

FComputeShaderRHIRef FWebGPURHI::RHICreateComputeShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	return new FWebGPUComputeShader(CreateShaderDesc.Code);
}


FBoundShaderStateRHIRef FWebGPURHI::RHICreateBoundShaderState(FRHIVertexDeclaration* VertexDeclaration, FRHIVertexShader* VertexShader, FRHIPixelShader* PixelShader, FRHIGeometryShader* GeometryShader)
{
	checkNoEntry();
	return FBoundShaderStateRHIRef();
}

void FWebGPURHI::RHIDispatchComputeShader(uint32 ThreadGroupCountX, uint32 ThreadGroupCountY, uint32 ThreadGroupCountZ)
{
	
}

void FWebGPURHI::RHIDispatchIndirectComputeShader(FRHIBuffer* ArgumentBuffer, uint32 ArgumentOffset)
{

}

void FWebGPURHI::RHISetStaticUniformBuffers(const FUniformBufferStaticBindings& InUniformBuffers)
{
//	printf("----> FWebGPURHI::RHISetStaticUniformBuffers, %d buffers!!!\n", InUniformBuffers.GetUniformBufferCount());
	FMemory::Memzero(StaticUniformBuffers.GetData(), StaticUniformBuffers.Num() * sizeof(FRHIUniformBuffer*));

	for (int32 Index = 0; Index < InUniformBuffers.GetUniformBufferCount(); ++Index)
	{
		StaticUniformBuffers[InUniformBuffers.GetSlot(Index)] = InUniformBuffers.GetUniformBuffer(Index);
	}
}

void FWebGPURHI::RHISetStaticUniformBuffer(FUniformBufferStaticSlot InSlot, FRHIUniformBuffer* InBuffer)
{
	StaticUniformBuffers[InSlot] = InBuffer;
}

static bool SetUniformBuffer(FWebGPUUniformBuffer* Buffer, FWebGPUShaderSetup* Shader, EShaderFrequency Frequency, uint16 BufferIndex)
{
	// -1 indicates that this buffer was optimized away in the shader, so don't set anything
	if (BufferIndex == 0xFFFF)
	{
		printf("SetUniformBuffer: Buffer %s was optimized away\n", Buffer->DebugName.Get());
		return false;
	}
	if (Buffer == nullptr || Shader == nullptr)
	{
		printf("SetUniformBuffer: Buffer: %p, Shader: %p\n", Buffer, Shader);
		return false;
	}

//	printf("[Shader %p] SetUniformBuffer %s: %d resource num, %d[%d] constantbuffer size, buffer index: %d, entries num: %d\n", Shader, Buffer->DebugName.Get(),  Buffer->GetResourceTable().Num(), Buffer->GetLayout().ConstantBufferSize, Buffer->GetSize(), BufferIndex, Shader->BGEntries.Num());

	bool bFound = false;
	if (Buffer->GetResourceTable().Num())
	{
		WebGPUGlobals.BoundUniformBuffers[Frequency][BufferIndex] = Buffer;
		WebGPUGlobals.DirtyUniformBuffers[Frequency] |= (1 << BufferIndex);
		
//		printf("   Setting Dirty UB[%d][%d]: %p, hash: %x, name: %s[dirty = %x]\n", (int)Frequency, BufferIndex, Buffer, Buffer->GetLayout().GetHash(), Buffer->DebugName.Get(), WebGPUGlobals.DirtyUniformBuffers[Frequency]);
		bFound = true;
	}

	if (Buffer->GetLayout().ConstantBufferSize)
	{
		uint16 BindingIndex = BufferIndex;// Shader->Header.UniformBuffers[BufferIndex].ConstantDataOriginalBindingIndex;
		for (wgpu::BindGroupEntry& Entry : Shader->BGEntries)
		{
//			printf("   SetUniformBuffer: Entry binding: %d\n", Entry.binding);

			if (Entry.binding == BindingIndex)
			{
				Entry.buffer = Buffer->Buffer;
				Entry.size = Buffer->GetSize();
				bFound = true;
				break;
			}
		}
	}

	return bFound;
}

void FWebGPURHI::RHISetShaderParameters(FRHIGraphicsShader* ShaderRHI, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters)
{
	wgpu::ShaderStage ShaderStage;
	FWebGPUShaderSetup* ShaderSetup = nullptr;

	switch (ShaderRHI->GetFrequency())
	{
		case SF_Vertex:
			ShaderStage = wgpu::ShaderStage::Vertex;
			ShaderSetup = ResourceCast(static_cast<FRHIVertexShader*>(ShaderRHI));
			break;
		case SF_Pixel: 
			ShaderStage = wgpu::ShaderStage::Fragment;
			ShaderSetup = ResourceCast(static_cast<FRHIPixelShader*>(ShaderRHI));
			break;
		case SF_Compute: 
//			ShaderStage = wgpu::ShaderStage::Compute;
//			ShaderSetup = ResourceCast(static_cast<FRHIComputeShader*>(ShaderRHI));
			return;
			break;
	}


	wgpu::Buffer GlobalBuffer = nullptr;
	int GlobalBinding;
	if (ShaderSetup->GlobalParametersCache.Num() > 0 && InParameters.Num() > 0)
	{
		check(InParameters.Num());

		GlobalBinding = InParameters[0].BufferIndex;
			
		wgpu::BufferDescriptor BufferDesc = {};
		BufferDesc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::Uniform;
		BufferDesc.size = ShaderSetup->GlobalParametersCache.Num();
		BufferDesc.mappedAtCreation = false;
		BufferDesc.label = "GlobalBuffer";
		GlobalBuffer = WebGPUGlobals.Device.CreateBuffer(&BufferDesc);

		if (InParametersData.Num() == ShaderSetup->GlobalParametersCache.Num())
		{
			//ShaderSetup->GlobalParametersCache = InParametersData;

			WebGPUGlobals.Queue.WriteBuffer(GlobalBuffer, 0, InParametersData.GetData(), InParametersData.Num());
		}
		else
		{
			for (const FRHIShaderParameter& Param : InParameters)
			{
				check(Param.BaseIndex < ShaderSetup->GlobalParametersCache.Num());
				check(Param.ByteOffset < InParametersData.Num());

				FMemory::Memcpy(&ShaderSetup->GlobalParametersCache[Param.BaseIndex], &InParametersData[Param.ByteOffset], Param.ByteSize);
			}

			WebGPUGlobals.Queue.WriteBuffer(GlobalBuffer, 0, ShaderSetup->GlobalParametersCache.GetData(), ShaderSetup->GlobalParametersCache.Num());
		}

		for (wgpu::BindGroupEntry& Entry : ShaderSetup->BGEntries)
		{
			if (Entry.binding == GlobalBinding)
			{
				Entry.buffer = GlobalBuffer;
				Entry.size = ShaderSetup->GlobalParametersCache.Num();
				break;
			}
		}
	}



	for (const FRHIShaderParameterResource& Res : InResourceParameters)
	{
		//if (Res.Type != FRHIShaderParameterResource::EType::Texture && 
		//	Res.Type != FRHIShaderParameterResource::EType::UniformBuffer && 
		//	Res.Type != FRHIShaderParameterResource::EType::Sampler)
		//{
		//	continue;
		//}

		bool bFound = false;

		// this will perform it's own BGEntries walking
		if (Res.Type == FRHIShaderParameterResource::EType::UniformBuffer)
		{
			bFound = SetUniformBuffer((FWebGPUUniformBuffer*)Res.Resource, ShaderSetup, ShaderRHI->GetFrequency(), Res.Index);
		}
		else
		{
			if (Res.Resource == nullptr || Res.Index == 0xFFFF)
			{
				continue;
			}
			uint16 FinalBinding = Res.Index;// ShaderSetup->Header.Globals[Res.Index].OriginalBindingIndex;

			switch (Res.Type)
			{
				case FRHIShaderParameterResource::EType::Texture:
				{
					FWebGPUTexture* Texture = (FWebGPUTexture*)Res.Resource;
					SetBinding(ShaderSetup, FinalBinding, Texture->TextureView);
					break;
				}
				case FRHIShaderParameterResource::EType::ResourceView:
				{
					FWebGPUShaderResourceView* SRV = (FWebGPUShaderResourceView*)Res.Resource;
					if (SRV->IsTexture())
					{
						SetBinding(ShaderSetup, FinalBinding, SRV->GetActiveTexture());
					}
					else
					{
						SetBinding(ShaderSetup, FinalBinding, SRV->GetActiveBuffer(), SRV->GetBuffer()->GetSize(), 0);
					}
					break;
				}
				case FRHIShaderParameterResource::EType::UnorderedAccessView:
					unimplemented();
					break;
				case FRHIShaderParameterResource::EType::Sampler:
				{
					FWebGPUSamplerState* Sampler = (FWebGPUSamplerState*)Res.Resource;
					SetBinding(ShaderSetup, FinalBinding, Sampler->State);
					break;
				}
				case FRHIShaderParameterResource::EType::ResourceCollection:
					unimplemented();
					break;
			}
		}
	}



	UE::RHICore::ApplyStaticUniformBuffers(ShaderRHI, StaticUniformBuffers,
		[ShaderRHI, ShaderSetup, this](int32 BufferIndex, FRHIUniformBuffer* InBuffer)
		{
			SetUniformBuffer(ResourceCast(InBuffer), ShaderSetup, ShaderRHI->GetFrequency(), BufferIndex);
		});



	
//	GnmContext,
//	GetShaderStage(ShaderRHI),
//	ConstantBuffer,
//	State.BoundUniformBuffers[ShaderFrequency],
//	State.DirtyUniformBuffers[ShaderFrequency],
//	InParametersData,
//	InParameters,
//	InResourceParameters

	/*if (WebGPUGlobals.FrameNum < 2) printf("%p) SetShaderParameters: %d BG Entries, %d BGL Entries\n", this, ShaderSetup->BGEntries.Num(),
		ShaderSetup->BGLEntries.Num());*/

	
	//if (WebGPUGlobals.FrameNum < 2) printf("%d) SetShaderParameters: %d ParamData, %d Params, %d ResParams, %d Bindless\n", WebGPUGlobals.FrameNum, InParametersData.Num(),
	//						 InParameters.Num(), InResourceParameters.Num(), InBindlessParameters.Num());
	//
	//for (const FRHIShaderParameter& Param : InParameters)
	//{
	//	if (WebGPUGlobals.FrameNum < 2) printf("  Parameter: buffer index: %d, bae index:  %d, offset: %d, siz: %d\n", Param.BufferIndex, Param.BaseIndex,
	//							 Param.ByteOffset, Param.ByteSize);
	//}
	//for (const FRHIShaderParameterResource& Param : InResourceParameters)
	//{
	//	if (WebGPUGlobals.FrameNum < 2) printf("  ResourceParameter: type: %d, index: %d\n", (int)Param.Type, Param.Index);
	//}
}

void FWebGPURHI::RHISetShaderParameters(FRHIComputeShader* Shader, TConstArrayView<uint8> InParametersData, TConstArrayView<FRHIShaderParameter> InParameters, TConstArrayView<FRHIShaderParameterResource> InResourceParameters, TConstArrayView<FRHIShaderParameterResource> InBindlessParameters)
{
	
}
