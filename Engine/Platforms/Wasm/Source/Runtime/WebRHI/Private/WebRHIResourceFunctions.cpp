// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHI.h"
#include "WebRHIShaders.h"
#include "WebRHIQueries.h"
#include "WebRHIQueue.h"
#include "WebRHIReplay.h"
#include "RHICoreBufferInitializer.h"
#include "RHICoreStats.h"
#include "RHICoreTextureInitializer.h"
#include "RHIResourceReplace.h"
#include "RHISurfaceDataConversion.h"
#include "RHITextureUtils.h"
#include "Math/PackedVector.h"
#include "ShaderParameterStruct.h"

namespace UE::WebRHI
{
	static FWebRHICommandContext& GetGraphicsContext(const FRHIContextArray& Contexts)
	{
		return static_cast<FWebRHICommandContext&>(Contexts[ERHIPipeline::Graphics]->GetLowestLevelContext());
	}

	static uint32 GetSubresourceKey(uint32 MipIndex, uint32 Layer)
	{
		return MipIndex | (Layer << 8);
	}

	struct FSubresourceLayout
	{
		uint32 Width = 1;
		uint32 Height = 1;
		uint32 Depth = 1;
		uint32 BytesPerRow = 0;
		uint32 Rows = 0;
	};

	static FSubresourceLayout GetSubresourceLayout(const FWebGpuTexture* Texture, uint32 MipIndex)
	{
		FSubresourceLayout Layout;
		Layout.Width = Texture->GetMipWidth(MipIndex);
		Layout.Height = Texture->GetMipHeight(MipIndex);
		Layout.Depth = Texture->GetMipDepth(MipIndex);
		const FIntPoint Block = GetBlockSize(Texture->Format);
		Layout.BytesPerRow = FMath::DivideAndRoundUp<uint32>(Layout.Width, Block.X) * GetBytesPerBlock(Texture->Format);
		Layout.Rows = FMath::DivideAndRoundUp<uint32>(Layout.Height, Block.Y);
		return Layout;
	}

	static void UploadSubresource(FWebGpuTexture* Texture, uint32 MipIndex, uint32 Layer, const uint8* Data, uint32 SourceStride, uint64 SourceSize)
	{
		if (!Texture->CanCopyFromBuffer())
		{
			UE_CALL_ONCE([] { UE_LOGF(LogWebRHI, Warning, "WebRHI skips initial data for depth textures other than depth16unorm, which WebGPU cannot copy from a buffer"); });
			return;
		}

		const FSubresourceLayout Layout = GetSubresourceLayout(Texture, MipIndex);
		const bool b3D = Texture->Dimension == WGPUTextureDimension_3D;
		CountUpload(EWebUploadSource::TextureInitialData, SourceSize);
		GetExecutor().Enqueue([Texture, MipIndex, Layer, Layout, b3D, Bytes = TArray<uint8>(Data, int64(SourceSize)), SourceStride]()
		{
			WGPUTexelCopyTextureInfo Destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
			Destination.texture = Texture->Handle;
			Destination.mipLevel = MipIndex;
			Destination.origin = { 0, 0, b3D ? 0 : Layer };
			WGPUTexelCopyBufferLayout BufferLayout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
			BufferLayout.bytesPerRow = SourceStride;
			BufferLayout.rowsPerImage = Layout.Rows;
			const FIntPoint Block = GetBlockSize(Texture->Format);
			const WGPUExtent3D Extent = { AlignArbitrary(Layout.Width, uint32(Block.X)), AlignArbitrary(Layout.Height, uint32(Block.Y)), b3D ? Layout.Depth : 1u };
			wgpuQueueWriteTexture(GetQueue().GetDevice().Queue, &Destination, Bytes.GetData(), Bytes.Num(), &BufferLayout, &Extent);
		});
	}

	static void UploadInitialData(FWebRHITexture* Texture, const uint8* Data, uint64 Size)
	{
		const FRHITextureDesc& Desc = Texture->GetDesc();
		const uint32 FaceCount = Desc.IsTextureCube() ? 6 : 1;
		for (uint32 Face = 0; Face < FaceCount; ++Face)
		{
			for (uint32 ArrayIndex = 0; ArrayIndex < Desc.ArraySize; ++ArrayIndex)
			{
				for (uint32 MipIndex = 0; MipIndex < Desc.NumMips; ++MipIndex)
				{
					uint64 Stride = 0;
					uint64 SubresourceSize = 0;
					const uint64 Offset = UE::RHITextureUtils::CalculateSubresourceOffset(Desc, Face, ArrayIndex, MipIndex, Stride, SubresourceSize);
					if (Offset + SubresourceSize > Size)
					{
						continue;
					}
					UploadSubresource(Texture->Gpu, MipIndex, ArrayIndex * FaceCount + Face, Data + Offset, uint32(Stride), SubresourceSize);
				}
			}
		}
	}

	static TOptional<FLinearColor> DecodeTexel(EPixelFormat Format, const uint8* Texel)
	{
		auto Unorm8 = [Texel](int32 Index) { return Texel[Index] / 255.0f; };
		switch (Format)
		{
		case PF_B8G8R8A8: return FLinearColor(Unorm8(2), Unorm8(1), Unorm8(0), Unorm8(3));
		case PF_R8G8B8A8: return FLinearColor(Unorm8(0), Unorm8(1), Unorm8(2), Unorm8(3));
		case PF_G8: case PF_R8: case PF_L8: return FLinearColor(Unorm8(0), Unorm8(0), Unorm8(0), 1.0f);
		case PF_A8: return FLinearColor(0.0f, 0.0f, 0.0f, Unorm8(0));
		case PF_R8G8: return FLinearColor(Unorm8(0), Unorm8(1), 0.0f, 1.0f);
		case PF_A2B10G10R10:
		{
			const uint32 Value = *reinterpret_cast<const uint32*>(Texel);
			return FLinearColor((Value & 1023) / 1023.0f, ((Value >> 10) & 1023) / 1023.0f, ((Value >> 20) & 1023) / 1023.0f, (Value >> 30) / 3.0f);
		}
		case PF_FloatRGBA:
		{
			const FFloat16* Half = reinterpret_cast<const FFloat16*>(Texel);
			return FLinearColor(Half[0].GetFloat(), Half[1].GetFloat(), Half[2].GetFloat(), Half[3].GetFloat());
		}
		case PF_A32B32G32R32F:
		{
			const float* Float = reinterpret_cast<const float*>(Texel);
			return FLinearColor(Float[0], Float[1], Float[2], Float[3]);
		}
		case PF_R16F: case PF_R16F_FILTER:
		{
			const float Value = reinterpret_cast<const FFloat16*>(Texel)->GetFloat();
			return FLinearColor(Value, Value, Value, 1.0f);
		}
		case PF_G16R16F: case PF_G16R16F_FILTER:
		{
			const FFloat16* Half = reinterpret_cast<const FFloat16*>(Texel);
			return FLinearColor(Half[0].GetFloat(), Half[1].GetFloat(), 0.0f, 1.0f);
		}
		case PF_R32_FLOAT: return FLinearColor(*reinterpret_cast<const float*>(Texel), 0.0f, 0.0f, 1.0f);
		case PF_G32R32F:
		{
			const float* Float = reinterpret_cast<const float*>(Texel);
			return FLinearColor(Float[0], Float[1], 0.0f, 1.0f);
		}
		case PF_D24: case PF_DepthStencil:
		{
			const float Value = *reinterpret_cast<const float*>(Texel);
			return FLinearColor(Value, Value, Value, 1.0f);
		}
		case PF_ShadowDepth:
		{
			const float Value = *reinterpret_cast<const uint16*>(Texel) / 65535.0f;
			return FLinearColor(Value, Value, Value, 1.0f);
		}
		case PF_FloatRGB: case PF_FloatR11G11B10:
		{
			FFloat3Packed Packed;
			Packed.v = *reinterpret_cast<const uint32*>(Texel);
			return Packed.ToLinearColor();
		}
		case PF_R32_UINT:
		{
			const float Value = float(*reinterpret_cast<const uint32*>(Texel));
			return FLinearColor(Value, Value, Value, 1.0f);
		}
		default:
		{
			UE_CALL_ONCE([Format] { UE_LOGF(LogWebRHI, Warning, "WebRHI cannot decode %ls texels; their surface reads return no data", GPixelFormats[Format].Name); });
			return {};
		}
		}
	}

	// Formats whose WebGPU bytes match what the shared surface converters read
	static bool UsesSharedConverter(EPixelFormat Format)
	{
		switch (Format)
		{
		case PF_G16: case PF_R16_UINT: case PF_R8G8B8A8: case PF_B8G8R8A8: case PF_A2B10G10R10:
		case PF_FloatRGBA: case PF_FloatRGB: case PF_FloatR11G11B10: case PF_A32B32G32R32F:
		case PF_A16B16G16R16: case PF_G16R16: case PF_G8: case PF_R8G8:
			return true;
		default:
			return false;
		}
	}

	// Depth reads back from the depth aspect alone, as float or unorm16
	static TOptional<FLinearColor> DecodeSurfaceTexel(EPixelFormat Format, const uint8* Texel, const FReadSurfaceDataFlags& InFlags)
	{
		if (Format != PF_D24 && Format != PF_DepthStencil && Format != PF_ShadowDepth)
		{
			return DecodeTexel(Format, Texel);
		}

		if (InFlags.GetOutputStencil())
		{
			static bool bLogged = false;
			if (!bLogged)
			{
				bLogged = true;
				UE_LOGF(LogWebRHI, Warning, "WebRHI cannot read back stencil; the surface reads as zero");
			}

			return FLinearColor::Transparent;
		}

		const float Depth = FMath::Min(InFlags.ComputeNormalizedDepth(DecodeTexel(Format, Texel)->R), 1.0f);
		return FLinearColor(Depth, Depth, Depth, 0.0f);
	}
}

using namespace UE::WebRHI;

FSamplerStateRHIRef FWebRHI::RHICreateSamplerState(const FSamplerStateInitializerRHI& Initializer)
{
	return new FWebRHISamplerState(Initializer);
}

FRasterizerStateRHIRef FWebRHI::RHICreateRasterizerState(const FRasterizerStateInitializerRHI& Initializer)
{
	return new FWebRHIRasterizerState(Initializer);
}

FDepthStencilStateRHIRef FWebRHI::RHICreateDepthStencilState(const FDepthStencilStateInitializerRHI& Initializer)
{
	return new FWebRHIDepthStencilState(Initializer);
}

FBlendStateRHIRef FWebRHI::RHICreateBlendState(const FBlendStateInitializerRHI& Initializer)
{
	return new FWebRHIBlendState(Initializer);
}

FVertexDeclarationRHIRef FWebRHI::RHICreateVertexDeclaration(const FVertexDeclarationElementList& Elements)
{
	return new FWebRHIVertexDeclaration(Elements);
}

FPixelShaderRHIRef FWebRHI::RHICreatePixelShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FWebRHIPixelShader* Shader = new FWebRHIPixelShader();
	Shader->Gpu = CreateGpuShader(CreateShaderDesc.Code, SF_Pixel, Shader);
	return Shader;
}

FVertexShaderRHIRef FWebRHI::RHICreateVertexShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FWebRHIVertexShader* Shader = new FWebRHIVertexShader();
	Shader->Gpu = CreateGpuShader(CreateShaderDesc.Code, SF_Vertex, Shader);
	return Shader;
}

FGeometryShaderRHIRef FWebRHI::RHICreateGeometryShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	UE_LOGF(LogWebRHI, Fatal, "WebGPU has no geometry shaders; the shader platform does not report them");
	return nullptr;
}

FComputeShaderRHIRef FWebRHI::RHICreateComputeShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FWebRHIComputeShader* Shader = new FWebRHIComputeShader();
	Shader->Gpu = CreateGpuShader(CreateShaderDesc.Code, SF_Compute, Shader);
	return Shader;
}

class FWebRHIBoundShaderState final : public FRHIBoundShaderState
{
public:
	FVertexDeclarationRHIRef VertexDeclaration;
	FVertexShaderRHIRef VertexShader;
	FPixelShaderRHIRef PixelShader;
};

FBoundShaderStateRHIRef FWebRHI::RHICreateBoundShaderState(FRHIVertexDeclaration* VertexDeclaration, FRHIVertexShader* VertexShader, FRHIPixelShader* PixelShader, FRHIGeometryShader* GeometryShader)
{
	FWebRHIBoundShaderState* State = new FWebRHIBoundShaderState();
	State->VertexDeclaration = VertexDeclaration;
	State->VertexShader = VertexShader;
	State->PixelShader = PixelShader;
	return State;
}

#if PLATFORM_SUPPORTS_MESH_SHADERS && PLATFORM_USE_FALLBACK_PSO
FBoundShaderStateRHIRef FWebRHI::RHICreateBoundShaderState(FRHIAmplificationShader* AmplificationShader, FRHIMeshShader* MeshShader, FRHIPixelShader* PixelShader)
{
	UE_LOGF(LogWebRHI, Fatal, "WebGPU has no mesh shaders; the shader platform does not report them");
	return nullptr;
}
#endif

FGraphicsPipelineStateRHIRef FWebRHI::RHICreateGraphicsPipelineState(const FGraphicsPipelineStateInitializer& Initializer)
{
	return new FWebRHIGraphicsPipelineState(Initializer);
}

uint64 FWebRHI::RHIGetMinimumAlignmentForBufferBackedSRV(EPixelFormat Format)
{
	return FMath::Max<uint64>(GPixelFormats[Format].BlockBytes, UE::WebRHI::GetQueue().GetDevice().Limits.minStorageBufferOffsetAlignment);
}

FComputePipelineStateRHIRef FWebRHI::RHICreateComputePipelineState(const FComputePipelineStateInitializer& Initializer)
{
	return new FWebRHIComputePipelineState(Initializer.ComputeShader);
}

FUniformBufferRHIRef FWebRHI::RHICreateUniformBuffer(const void* Contents, const FRHIUniformBufferLayout* Layout, EUniformBufferUsage Usage, EUniformBufferValidation Validation)
{
	return new FWebRHIUniformBuffer(Layout, Contents);
}

void FWebRHI::RHIUpdateUniformBuffer(FRHICommandListBase& RHICmdList, FRHIUniformBuffer* UniformBufferRHI, const void* Contents)
{
	FWebRHIUniformBuffer* UniformBuffer = static_cast<FWebRHIUniformBuffer*>(UniformBufferRHI);
	const FRHIUniformBufferLayout& Layout = UniformBuffer->GetLayout();

	FWebUniformRegion NewRegion;
	if (Layout.ConstantBufferSize > 0)
	{
		NewRegion = AllocateUniform(Layout.ConstantBufferSize);
		WriteUniform(NewRegion, Contents, EWebUploadSource::UniformBufferUpdate);
	}

	TArray<FRHIResource*> Resources;
	for (const FRHIUniformBufferResource& Parameter : Layout.Resources)
	{
		FRHIResource* Resource = GetShaderParameterResourceRHI(Contents, Parameter.MemberOffset, Parameter.MemberType);
		if (Resource)
		{
			Resource->AddRef();
		}
		Resources.Add(Resource);
	}

	RHICmdList.EnqueueLambdaMultiPipe(ERHIPipeline::Graphics, FRHICommandListBase::EThreadFence::Enabled, TEXT("WebRHIUpdateUniformBuffer"),
		[UniformBuffer, NewRegion, Resources = MoveTemp(Resources)](const FRHIContextArray& Contexts)
		{
			if (NewRegion.Page)
			{
				GetGraphicsContext(Contexts).RecordRetireUniform(UniformBuffer->Region);
				UniformBuffer->Region = NewRegion;
			}
			UniformBuffer->SetResources(Resources);
			GetGraphicsContext(Contexts).OnUniformBufferUpdated(UniformBuffer);
			for (FRHIResource* Resource : Resources)
			{
				if (Resource)
				{
					Resource->Release();
				}
			}
		});
}

void FWebRHI::RHIReplaceResources(FRHICommandListBase& RHICmdList, TArray<FRHIResourceReplaceInfo>&& ReplaceInfos)
{
	RHICmdList.EnqueueLambdaMultiPipe(ERHIPipeline::Graphics, FRHICommandListBase::EThreadFence::Enabled, TEXT("WebRHIReplaceResources"),
		[Infos = MoveTemp(ReplaceInfos)](const FRHIContextArray& Contexts)
		{
			for (const FRHIResourceReplaceInfo& Info : Infos)
			{
				if (Info.GetType() != FRHIResourceReplaceInfo::EType::Buffer)
				{
					continue;
				}
				FWebRHIBuffer* Dst = static_cast<FWebRHIBuffer*>(Info.GetBuffer().Dst);
				FWebRHIBuffer* Src = static_cast<FWebRHIBuffer*>(Info.GetBuffer().Src);
				if (Src)
				{
					Dst->TakeOwnership(*Src);
				}
				else
				{
					GetGraphicsContext(Contexts).RecordDeleteBuffer(Dst->ReleaseOwnership());
				}
			}
		});
}

FRHIBufferInitializer FWebRHI::RHICreateBufferInitializer(FRHICommandListBase& RHICmdList, const FRHIBufferCreateDesc& CreateDesc)
{
	FWebRHIBuffer* Buffer = new FWebRHIBuffer(CreateDesc);
	switch (CreateDesc.InitAction)
	{
	case ERHIBufferInitAction::Default:
	case ERHIBufferInitAction::Zeroed:
		// WebGPU zero-initializes every buffer
		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	case ERHIBufferInitAction::ResourceArray:
		check(CreateDesc.InitialData);
		WriteGpuBuffer(Buffer->Gpu, 0, CreateDesc.InitialData->GetResourceData(), CreateDesc.InitialData->GetResourceDataSize(), EWebUploadSource::BufferInitialData);
		CreateDesc.InitialData->Discard();
		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	case ERHIBufferInitAction::Initializer:
	{
		void* Memory = FMemory::Malloc(FMath::Max<uint64>(CreateDesc.Size, 4), 16);
		return UE::RHICore::FCustomBufferInitializer(RHICmdList, Buffer, Memory, CreateDesc.Size,
			[Buffer = TRefCountPtr<FWebRHIBuffer>(Buffer), Memory = UE::RHICore::FInitializerScopedMemory(Memory)](FRHICommandListBase&) mutable
			{
				WriteGpuBuffer(Buffer->Gpu, 0, Memory.Pointer, Buffer->GetSize(), EWebUploadSource::BufferInitialData);
				return TRefCountPtr<FRHIBuffer>(MoveTemp(Buffer));
			});
	}
	default:
		return UE::RHICore::HandleUnknownBufferInitializerInitAction(RHICmdList, CreateDesc);
	}
}

void* FWebRHI::RHILockBuffer(FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI, uint32 Offset, uint32 Size, EResourceLockMode LockMode)
{
	FWebRHIBuffer* Buffer = static_cast<FWebRHIBuffer*>(BufferRHI);
	checkf(!Buffer->LockData, TEXT("WebRHI: buffer '%s' is already locked"), *Buffer->GetName().ToString());
	// WebGPU writes and copies buffers in whole 4-byte words, so the lock covers whole words
	const uint32 AlignedOffset = AlignDown(Offset, 4u);
	const uint32 End = Offset + Size;
	const uint32 AlignedEnd = Align(End, 4u);
	Buffer->LockOffset = AlignedOffset;
	Buffer->LockSize = AlignedEnd - AlignedOffset;
	Buffer->LockMode = LockMode;
	Buffer->LockData = FMemory::Malloc(FMath::Max(Buffer->LockSize, 4u), 16);
	uint8* const LockData = static_cast<uint8*>(Buffer->LockData);

	const bool bPartialEdge = AlignedOffset != Offset || (AlignedEnd != End && End < Buffer->GetSize());
	const bool bReadEdges = LockMode != RLM_ReadOnly && bPartialEdge;
	ensureMsgf(!bReadEdges, TEXT("WebRHI: buffer '%s' is locked for write at a range not aligned to 4 bytes (offset %u, size %u); its edge words are read back first"), *Buffer->GetName().ToString(), Offset, Size);
	if (LockMode == RLM_ReadOnly || bReadEdges)
	{
		// A read lock needs the immediate list; the edge words of an unaligned write, already ensured above, read what is submitted
		if (LockMode == RLM_ReadOnly || RHICmdList.IsImmediate())
		{
			RHICmdList.GetAsImmediate().ImmediateFlush(EImmediateFlushType::FlushRHIThread);
		}

		bool bMapped = false;
		GetExecutor().EnqueueAsyncAndWait([Gpu = Buffer->Gpu, CopyOffset = uint64(AlignedOffset), CopySize = uint64(Buffer->LockSize), Data = LockData, &bMapped](FWebRHIExecutor::FDone&& Done)
		{
			WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
			Desc.size = CopySize;
			Desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
			WGPUBuffer Readback = wgpuDeviceCreateBuffer(GetQueue().GetDevice().Device, &Desc);
			WGPUCommandEncoder Encoder = BeginImmediateEncoder();
			wgpuCommandEncoderCopyBufferToBuffer(Encoder, Gpu->Handle, Gpu->BaseOffset + CopyOffset, Readback, 0, CopySize);
			SubmitImmediateEncoder(Encoder);
			MapAndReadAsync(Readback, 0, CopySize, Data, [Done = MoveTemp(Done), &bMapped](bool bWasMapped) mutable
			{
				bMapped = bWasMapped;
				Done();
			});
			wgpuBufferRelease(Readback);
		});

		if (!bMapped && LockMode == RLM_ReadOnly)
		{
			return nullptr;
		}

		if (!bMapped)
		{
			FMemory::Memzero(LockData, Buffer->LockSize);
		}
	}
	else
	{
		FMemory::Memzero(LockData + (End - AlignedOffset), AlignedEnd - End);
	}

	return LockData + (Offset - AlignedOffset);
}

void FWebRHI::RHIUnlockBuffer(FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI)
{
	FWebRHIBuffer* Buffer = static_cast<FWebRHIBuffer*>(BufferRHI);
	check(Buffer->LockData);
	uint8* Data = static_cast<uint8*>(Buffer->LockData);
	Buffer->LockData = nullptr;
	if (Buffer->LockMode == RLM_ReadOnly)
	{
		FMemory::Free(Data);
		return;
	}

	const uint32 Offset = Buffer->LockOffset;
	const uint32 Size = Buffer->LockSize;
	const EBufferUsageFlags Usage = Buffer->GetUsage();
	const bool bWholeBuffer = Offset == 0 && Size >= Buffer->GetSize();
	const bool bRenames = EnumHasAnyFlags(Usage, EBufferUsageFlags::Dynamic | EBufferUsageFlags::Volatile) && Buffer->LockMode == RLM_WriteOnly;
	const bool bDiscard = bWholeBuffer || bRenames;
	const EWebUploadSource Source = EnumHasAnyFlags(Usage, EBufferUsageFlags::VertexBuffer) ? EWebUploadSource::LockedVertexBuffer
		: EnumHasAnyFlags(Usage, EBufferUsageFlags::IndexBuffer) ? EWebUploadSource::LockedIndexBuffer
		: EnumHasAnyFlags(Usage, EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::ByteAddressBuffer | EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource) ? EWebUploadSource::LockedStorageBuffer
		: EWebUploadSource::LockedOtherBuffer;
	RHICmdList.EnqueueLambdaMultiPipe(ERHIPipeline::Graphics, FRHICommandListBase::EThreadFence::Disabled, TEXT("WebRHIUnlockBuffer"),
		[Buffer = TRefCountPtr<FWebRHIBuffer>(Buffer), Data, Offset, Size, bDiscard, Source](const FRHIContextArray& Contexts)
		{
			GetGraphicsContext(Contexts).RecordUploadBuffer(Buffer->Gpu, Offset, Size, Data, bDiscard, Source);
		});
}

#if ENABLE_LOW_LEVEL_MEM_TRACKER || UE_MEMORY_TRACE_ENABLED
// GPU allocations are not tracked by LLM yet.
void FWebRHI::RHIUpdateAllocationTags(FRHICommandListBase& RHICmdList, FRHIBuffer* Buffer)
{
}
#endif

FDynamicRHI::FRHICalcTextureSizeResult FWebRHI::RHICalcTexturePlatformSize(FRHITextureDesc const& Desc, uint32 FirstMipIndex)
{
	FRHICalcTextureSizeResult Result;
	Result.Size = CalcTextureSize(Desc, FirstMipIndex);
	Result.Align = 256;
	return Result;
}

// The browser does not report GPU memory; the stats are what WebRHI allocated and the configured pool size.
void FWebRHI::RHIGetTextureMemoryStats(FTextureMemoryStats& OutStats)
{
	UE::RHICore::FillBaselineTextureMemoryStats(OutStats);
}

bool FWebRHI::RHIGetTextureMemoryVisualizeData(FColor* TextureData, int32 SizeX, int32 SizeY, int32 Pitch, int32 PixelSize)
{
	return false;
}

FRHITextureInitializer FWebRHI::RHICreateTextureInitializer(FRHICommandListBase& RHICmdList, const FRHITextureCreateDesc& CreateDesc)
{
	FWebRHITexture* Texture = new FWebRHITexture(CreateDesc);
	switch (CreateDesc.InitAction)
	{
	case ERHITextureInitAction::Default:
		return UE::RHICore::FDefaultTextureInitializer(RHICmdList, Texture);
	case ERHITextureInitAction::BulkData:
		check(CreateDesc.BulkData);
		UploadInitialData(Texture, static_cast<const uint8*>(CreateDesc.BulkData->GetResourceBulkData()), CreateDesc.BulkData->GetResourceBulkDataSize());
		CreateDesc.BulkData->Discard();
		return UE::RHICore::FDefaultTextureInitializer(RHICmdList, Texture);
	case ERHITextureInitAction::DataProvider:
	case ERHITextureInitAction::Initializer:
	{
		const uint64 Size = UE::RHITextureUtils::CalculateTexturePlaneSize(CreateDesc) * CreateDesc.ArraySize * (CreateDesc.IsTextureCube() ? 6 : 1);
		void* Memory = FMemory::Malloc(Size, 16);
		UE::RHICore::FDefaultLayoutTextureInitializer Initializer(RHICmdList, Texture, Memory, Size,
			[Texture = TRefCountPtr<FWebRHITexture>(Texture), Memory = UE::RHICore::FInitializerScopedMemory(Memory), Size](FRHICommandListBase&) mutable
			{
				UploadInitialData(Texture, static_cast<const uint8*>(Memory.Pointer), Size);
				return TRefCountPtr<FRHITexture>(MoveTemp(Texture));
			});
		if (CreateDesc.InitAction == ERHITextureInitAction::DataProvider)
		{
			UE::RHICore::FillTextureInitializerFromDataProvider(Initializer, Texture->GetDesc(), *CreateDesc.DataProvider);
		}
		return MoveTemp(Initializer);
	}
	default:
		return UE::RHICore::HandleUnknownTextureInitializerInitAction(RHICmdList, CreateDesc);
	}
}

FTextureRHIRef FWebRHI::RHIAsyncCreateTexture2D(uint32 SizeX, uint32 SizeY, uint8 Format, uint32 NumMips, ETextureCreateFlags Flags, ERHIAccess InResourceState, void** InitialMipData, uint32 NumInitialMips, const TCHAR* DebugName, FGraphEventRef& OutCompletionEvent)
{
	const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(DebugName, SizeX, SizeY, EPixelFormat(Format))
		.SetFlags(Flags)
		.SetNumMips(NumMips)
		.SetInitialState(InResourceState);
	FWebRHITexture* Texture = new FWebRHITexture(Desc);
	for (uint32 MipIndex = 0; MipIndex < NumInitialMips; ++MipIndex)
	{
		if (InitialMipData[MipIndex])
		{
			uint64 Stride = 0;
			const uint64 Size = UE::RHITextureUtils::CalculateTextureMipSize(Desc, MipIndex, Stride);
			UploadSubresource(Texture->Gpu, MipIndex, 0, static_cast<const uint8*>(InitialMipData[MipIndex]), uint32(Stride), Size);
		}
	}
	OutCompletionEvent = nullptr;
	return Texture;
}

FShaderResourceViewRHIRef FWebRHI::RHICreateShaderResourceView(FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
{
	return new FWebRHIShaderResourceView(Resource, ViewDesc);
}

FUnorderedAccessViewRHIRef FWebRHI::RHICreateUnorderedAccessView(FRHICommandListBase& RHICmdList, FRHIViewableResource* Resource, FRHIViewDesc const& ViewDesc)
{
	return new FWebRHIUnorderedAccessView(Resource, ViewDesc);
}

uint32 FWebRHI::RHIComputeMemorySize(FRHITexture* TextureRHI)
{
	return TextureRHI ? uint32(RHICalcTexturePlatformSize(TextureRHI->GetDesc(), 0).Size) : 0;
}

FRHILockTextureResult FWebRHI::RHILockTexture(FRHICommandListImmediate& RHICmdList, const FRHILockTextureArgs& Arguments)
{
	FWebRHITexture* Texture = FWebRHITexture::Cast(Arguments.Texture);
	const uint32 Layer = Arguments.ArrayIndex * (Texture->Gpu->bCube ? 6 : 1) + Arguments.FaceIndex;
	const FSubresourceLayout Layout = GetSubresourceLayout(Texture->Gpu, Arguments.MipIndex);

	FWebRHITexture::FLock Lock;
	Lock.Stride = Layout.BytesPerRow;
	Lock.Size = uint64(Layout.BytesPerRow) * Layout.Rows * Layout.Depth;
	Lock.Data = FMemory::Malloc(Lock.Size, 16);
	Lock.Mode = Arguments.LockMode;

	bool bHasData = true;
	if (Arguments.LockMode == RLM_ReadOnly)
	{
		TArray<uint8> Bytes;
		uint32 BytesPerRow = 0;
		ReadTexture(Texture, Arguments.MipIndex, Layer, FIntRect(0, 0, Layout.Width, Layout.Height), Layout.Depth, Bytes, BytesPerRow);
		bHasData = !Bytes.IsEmpty();
		for (uint32 Row = 0; bHasData && Row < Layout.Rows * Layout.Depth; ++Row)
		{
			FMemory::Memcpy(static_cast<uint8*>(Lock.Data) + uint64(Row) * Lock.Stride, Bytes.GetData() + uint64(Row) * BytesPerRow, Lock.Stride);
		}
	}

	{
		FScopeLock ScopeLock(&Texture->LockMutex);
		Texture->Locks.Add(GetSubresourceKey(Arguments.MipIndex, Layer), Lock);
	}

	FRHILockTextureResult Result;
	Result.Data = bHasData ? Lock.Data : nullptr;
	Result.Stride = Lock.Stride;
	Result.ByteCount = Lock.Size;
	return Result;
}

void FWebRHI::RHIUnlockTexture(FRHICommandListImmediate& RHICmdList, const FRHILockTextureArgs& Arguments)
{
	FWebRHITexture* Texture = FWebRHITexture::Cast(Arguments.Texture);
	const uint32 Layer = Arguments.ArrayIndex * (Texture->Gpu->bCube ? 6 : 1) + Arguments.FaceIndex;
	FWebRHITexture::FLock Lock;
	{
		FScopeLock ScopeLock(&Texture->LockMutex);
		verify(Texture->Locks.RemoveAndCopyValue(GetSubresourceKey(Arguments.MipIndex, Layer), Lock));
	}

	if (Lock.Mode == RLM_ReadOnly)
	{
		FMemory::Free(Lock.Data);
		return;
	}

	const FSubresourceLayout Layout = GetSubresourceLayout(Texture->Gpu, Arguments.MipIndex);
	RHICmdList.EnqueueLambdaMultiPipe(ERHIPipeline::Graphics, FRHICommandListBase::EThreadFence::Disabled, TEXT("WebRHIUnlockTexture"),
		[Gpu = Texture->Gpu, Texture = TRefCountPtr<FWebRHITexture>(Texture), MipIndex = Arguments.MipIndex, Layer, Layout, Lock](const FRHIContextArray& Contexts)
		{
			GetGraphicsContext(Contexts).RecordUploadTexture(Gpu, MipIndex, FIntVector(0, 0, Layer), FIntVector(Layout.Width, Layout.Height, Layout.Depth), Lock.Stride, Layout.Rows, static_cast<uint8*>(Lock.Data));
		});
}

void FWebRHI::RHIUpdateTexture2D(FRHICommandListBase& RHICmdList, FRHITexture* TextureRHI, uint32 MipIndex, const FUpdateTextureRegion2D& UpdateRegion, uint32 SourcePitch, const uint8* SourceData)
{
	FUpdateTextureRegion3D Region3D;
	Region3D.DestX = UpdateRegion.DestX;
	Region3D.DestY = UpdateRegion.DestY;
	Region3D.DestZ = 0;
	Region3D.SrcX = 0;
	Region3D.SrcY = 0;
	Region3D.SrcZ = 0;
	Region3D.Width = UpdateRegion.Width;
	Region3D.Height = UpdateRegion.Height;
	Region3D.Depth = 1;

	const WGPUTextureFormat Format = FWebRHITexture::Cast(TextureRHI)->Gpu->Format;
	const FIntPoint Block = GetBlockSize(Format);
	const uint8* RegionData = SourceData + uint64(UpdateRegion.SrcY / Block.Y) * SourcePitch + uint64(UpdateRegion.SrcX / Block.X) * GetBytesPerBlock(Format);
	RHIUpdateTexture3D(RHICmdList, TextureRHI, MipIndex, Region3D, SourcePitch, SourcePitch * FMath::DivideAndRoundUp<uint32>(UpdateRegion.Height, Block.Y), RegionData);
}

void FWebRHI::RHIUpdateTexture3D(FRHICommandListBase& RHICmdList, FRHITexture* TextureRHI, uint32 MipIndex, const FUpdateTextureRegion3D& UpdateRegion, uint32 SourceRowPitch, uint32 SourceDepthPitch, const uint8* SourceData)
{
	check(UpdateRegion.SrcX == 0 && UpdateRegion.SrcY == 0 && UpdateRegion.SrcZ == 0);
	FWebRHITexture* Texture = FWebRHITexture::Cast(TextureRHI);
	FWebGpuTexture* Gpu = Texture->Gpu;
	const FIntPoint Block = GetBlockSize(Gpu->Format);
	const uint32 BlockBytes = GetBytesPerBlock(Gpu->Format);
	const uint32 RowBytes = FMath::DivideAndRoundUp<uint32>(UpdateRegion.Width, Block.X) * BlockBytes;
	const uint32 Rows = FMath::DivideAndRoundUp<uint32>(UpdateRegion.Height, Block.Y);
	const uint32 Depth = FMath::Max<uint32>(UpdateRegion.Depth, 1);

	uint8* Data = static_cast<uint8*>(FMemory::Malloc(uint64(RowBytes) * Rows * Depth, 16));
	for (uint32 Z = 0; Z < Depth; ++Z)
	{
		for (uint32 Row = 0; Row < Rows; ++Row)
		{
			const uint8* Source = SourceData + uint64(Z) * SourceDepthPitch + uint64(Row) * SourceRowPitch;
			FMemory::Memcpy(Data + (uint64(Z) * Rows + Row) * RowBytes, Source, RowBytes);
		}
	}

	const FIntVector Origin(UpdateRegion.DestX, UpdateRegion.DestY, UpdateRegion.DestZ);
	const FIntVector Extent(UpdateRegion.Width, UpdateRegion.Height, Depth);
	RHICmdList.EnqueueLambdaMultiPipe(ERHIPipeline::Graphics, FRHICommandListBase::EThreadFence::Disabled, TEXT("WebRHIUpdateTexture"),
		[Texture = TRefCountPtr<FWebRHITexture>(Texture), Gpu, MipIndex, Origin, Extent, RowBytes, Rows, Data](const FRHIContextArray& Contexts)
		{
			GetGraphicsContext(Contexts).RecordUploadTexture(Gpu, MipIndex, Origin, Extent, RowBytes, Rows, Data);
		});
}

void FWebRHI::ReadTexture(FRHITexture* TextureRHI, uint32 MipIndex, uint32 Slice, const FIntRect& Rect, uint32 Depth, TArray<uint8>& OutData, uint32& OutBytesPerRow)
{
	FWebGpuTexture* Gpu = FWebRHITexture::Cast(TextureRHI)->Gpu;
	if (IsInRenderingThread())
	{
		FRHICommandListImmediate::Get().ImmediateFlush(EImmediateFlushType::FlushRHIThread);
	}
	const FIntPoint Block = GetBlockSize(Gpu->Format);
	const uint32 BlockBytes = Gpu->bDepth ? (Gpu->Format == WGPUTextureFormat_Depth16Unorm ? 2u : 4u) : GetBytesPerBlock(Gpu->Format);
	const bool bCopiesWholeSubresource = Gpu->bDepth;
	const FIntRect CopyRect = bCopiesWholeSubresource ? FIntRect(0, 0, int32(Gpu->GetMipWidth(MipIndex)), int32(Gpu->GetMipHeight(MipIndex))) : Rect;
	const uint32 Width = uint32(CopyRect.Width());
	const uint32 Height = uint32(CopyRect.Height());
	const uint32 BytesPerRow = Align(FMath::DivideAndRoundUp<uint32>(Width, Block.X) * BlockBytes, 256u);
	const uint32 Rows = FMath::DivideAndRoundUp<uint32>(Height, Block.Y);
	OutBytesPerRow = BytesPerRow;
	OutData.Reset();
	if (SkipDepth24PlusBufferCopy(Gpu->Format))
	{
		return;
	}

	const bool bIsMultisampled = Gpu->NumSamples > 1;
	const bool bStencilAspect = false;
	const EWebTextureSampleType SampleType = GetNaturalSampleType(Gpu->Format, bStencilAspect);
	const bool bIsResolvable = !Gpu->bDepth && SampleType != EWebTextureSampleType::Sint && SampleType != EWebTextureSampleType::Uint;
	if (bIsMultisampled && !bIsResolvable)
	{
		UE_LOGF(LogWebRHI, Warning, "Skipping a multisampled depth or integer readback, which WebGPU cannot resolve");
		return;
	}

	OutData.SetNumZeroed(uint64(BytesPerRow) * Rows * Depth);

	bool bMapped = false;
	GetExecutor().EnqueueAsyncAndWait([Gpu, MipIndex, Slice, CopyRect, Depth, Width, Height, BytesPerRow, Rows, bIsMultisampled, &OutData, &bMapped](FWebRHIExecutor::FDone&& Done)
	{
		WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		Desc.size = OutData.Num();
		Desc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
		WGPUBuffer Readback = wgpuDeviceCreateBuffer(GetQueue().GetDevice().Device, &Desc);

		WGPUTexelCopyTextureInfo Source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
		Source.texture = GetTextureHandle(Gpu);
		Source.mipLevel = MipIndex;
		const bool b3D = Gpu->Dimension == WGPUTextureDimension_3D;
		Source.origin = { uint32(CopyRect.Min.X), uint32(CopyRect.Min.Y), Slice };
		Source.aspect = Gpu->bDepth ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
		WGPUTexelCopyBufferInfo Destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
		Destination.buffer = Readback;
		Destination.layout.bytesPerRow = BytesPerRow;
		Destination.layout.rowsPerImage = Rows;
		const WGPUExtent3D Extent = { Width, Height, b3D ? Depth : 1u };

		WGPUCommandEncoder Encoder = BeginImmediateEncoder();
		WGPUTexture Resolved = nullptr;
		if (bIsMultisampled)
		{
			WGPUTextureDescriptor ResolvedDesc = WGPU_TEXTURE_DESCRIPTOR_INIT;
			ResolvedDesc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
			ResolvedDesc.size = { Gpu->Width, Gpu->Height, 1 };
			const bool bUseSrgb = Gpu->bSRGB && Gpu->SrgbFormat != WGPUTextureFormat_Undefined;
			ResolvedDesc.format = bUseSrgb ? Gpu->SrgbFormat : Gpu->Format;
			Resolved = wgpuDeviceCreateTexture(GetQueue().GetDevice().Device, &ResolvedDesc);
			WGPUTextureView ResolvedView = wgpuTextureCreateView(Resolved, nullptr);

			WGPURenderPassColorAttachment Attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
			Attachment.view = Gpu->GetRenderTargetView(0, 0, bUseSrgb);
			Attachment.resolveTarget = ResolvedView;
			Attachment.loadOp = WGPULoadOp_Load;
			Attachment.storeOp = WGPUStoreOp_Store;
			WGPURenderPassDescriptor PassDesc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
			PassDesc.colorAttachmentCount = 1;
			PassDesc.colorAttachments = &Attachment;
			WGPURenderPassEncoder Pass = wgpuCommandEncoderBeginRenderPass(Encoder, &PassDesc);
			wgpuRenderPassEncoderEnd(Pass);
			wgpuRenderPassEncoderRelease(Pass);
			wgpuTextureViewRelease(ResolvedView);
			Source.texture = Resolved;
		}

		wgpuCommandEncoderCopyTextureToBuffer(Encoder, &Source, &Destination, &Extent);
		SubmitImmediateEncoder(Encoder);
		MapAndReadAsync(Readback, 0, OutData.Num(), OutData.GetData(), [Done = MoveTemp(Done), &bMapped](bool bWasMapped) mutable
		{
			bMapped = bWasMapped;
			Done();
		});
		wgpuBufferRelease(Readback);
		if (Resolved)
		{
			wgpuTextureRelease(Resolved);
		}
	});

	if (!bMapped)
	{
		OutData.Reset();
		return;
	}

	if (CopyRect == Rect)
	{
		return;
	}

	const uint32 RectRows = uint32(Rect.Height());
	const uint64 RectRowBytes = uint64(Rect.Width()) * BlockBytes;
	uint8* const Bytes = OutData.GetData();
	for (uint32 Row = 0; Row < RectRows; ++Row)
	{
		FMemory::Memmove(Bytes + uint64(Row) * BytesPerRow, Bytes + uint64(Rect.Min.Y + Row) * BytesPerRow + uint64(Rect.Min.X) * BlockBytes, RectRowBytes);
	}

	OutData.SetNum(uint64(BytesPerRow) * RectRows);
}

void FWebRHI::RHIReadSurfaceData(FRHITexture* TextureRHI, FIntRect Rect, TArray<FColor>& OutData, FReadSurfaceDataFlags InFlags)
{
	const EPixelFormat Format = TextureRHI->GetFormat();
	const uint32 Slice = TextureRHI->GetDesc().IsTextureCube() ? uint32(InFlags.GetCubeFace()) + 6 * InFlags.GetArrayIndex() : InFlags.GetArrayIndex();
	TArray<uint8> Bytes;
	uint32 BytesPerRow = 0;
	ReadTexture(TextureRHI, InFlags.GetMip(), Slice, Rect, 1, Bytes, BytesPerRow);
	if (Bytes.IsEmpty())
	{
		OutData.Empty();
		return;
	}

	const uint32 Width = uint32(Rect.Width());
	const uint32 Height = uint32(Rect.Height());
	OutData.SetNumUninitialized(Width * Height);
	if (Format == PF_R8)
	{
		ConvertRawR8DataToFColor(Width, Height, Bytes.GetData(), BytesPerRow, OutData.GetData());
		return;
	}

	// The other RHIs' conversion: gamma is applied to float formats only, unorm data is already in display space
	if (!UsesSharedConverter(Format) || !ConvertRAWSurfaceDataToFColor(Format, Width, Height, Bytes.GetData(), BytesPerRow, OutData.GetData(), InFlags))
	{
		const uint32 TexelBytes = GetBytesPerBlock(FWebRHITexture::Cast(TextureRHI)->Gpu->Format);
		const bool bLinearToGamma = InFlags.GetLinearToGamma() && Format != PF_L8;
		for (uint32 Y = 0; Y < Height; ++Y)
		{
			for (uint32 X = 0; X < Width; ++X)
			{
				const TOptional<FLinearColor> Color = DecodeSurfaceTexel(Format, Bytes.GetData() + uint64(Y) * BytesPerRow + X * TexelBytes, InFlags);
				if (!Color)
				{
					OutData.Empty();
					return;
				}

				OutData[Y * Width + X] = Color->ToFColor(bLinearToGamma);
			}
		}
	}
}

void FWebRHI::RHIReadSurfaceData(FRHITexture* TextureRHI, FIntRect Rect, TArray<FLinearColor>& OutData, FReadSurfaceDataFlags InFlags)
{
	const EPixelFormat Format = TextureRHI->GetFormat();
	const uint32 Slice = TextureRHI->GetDesc().IsTextureCube() ? uint32(InFlags.GetCubeFace()) + 6 * InFlags.GetArrayIndex() : InFlags.GetArrayIndex();
	TArray<uint8> Bytes;
	uint32 BytesPerRow = 0;
	ReadTexture(TextureRHI, InFlags.GetMip(), Slice, Rect, 1, Bytes, BytesPerRow);
	if (Bytes.IsEmpty())
	{
		OutData.Empty();
		return;
	}

	const uint32 Width = uint32(Rect.Width());
	const uint32 Height = uint32(Rect.Height());
	OutData.SetNumUninitialized(Width * Height);
	const bool bShared = UsesSharedConverter(Format) && Format != PF_G8 && Format != PF_R8G8;
	if (!bShared || !ConvertRAWSurfaceDataToFLinearColor(Format, Width, Height, Bytes.GetData(), BytesPerRow, OutData.GetData(), InFlags))
	{
		const uint32 TexelBytes = GetBytesPerBlock(FWebRHITexture::Cast(TextureRHI)->Gpu->Format);
		for (uint32 Y = 0; Y < Height; ++Y)
		{
			for (uint32 X = 0; X < Width; ++X)
			{
				const TOptional<FLinearColor> Color = DecodeSurfaceTexel(Format, Bytes.GetData() + uint64(Y) * BytesPerRow + X * TexelBytes, InFlags);
				if (!Color)
				{
					OutData.Empty();
					return;
				}

				OutData[Y * Width + X] = *Color;
			}
		}
	}
}

void FWebRHI::RHIMapStagingSurface(FRHITexture* TextureRHI, FRHIGPUFence* FenceRHI, void*& OutData, int32& OutWidth, int32& OutHeight, uint32 GPUIndex)
{
	FWebGpuTexture* Gpu = FWebRHITexture::Cast(TextureRHI)->Gpu;
	checkf(Gpu->StagingSize > 0, TEXT("WebRHI: MapStagingSurface needs a CPUReadback texture"));
	// The map completes once the GPU work that writes the staging buffer has, so no fence wait is needed first
	Gpu->Mapped.SetNumUninitialized(Gpu->StagingSize);
	bool bMapped = false;
	GetExecutor().EnqueueAsyncAndWait([Gpu, &bMapped](FWebRHIExecutor::FDone&& Done)
	{
		MapAndReadAsync(Gpu->Staging, 0, Gpu->StagingSize, Gpu->Mapped.GetData(), [Done = MoveTemp(Done), &bMapped](bool bWasMapped) mutable
		{
			bMapped = bWasMapped;
			Done();
		});
	});
	OutData = bMapped ? Gpu->Mapped.GetData() : nullptr;
	// The row pitch in blocks, which is texels for uncompressed formats
	OutWidth = int32(Gpu->StagingBytesPerRow / GetBytesPerBlock(Gpu->Format));
	OutHeight = int32(Gpu->Height);
}

void FWebRHI::RHIUnmapStagingSurface(FRHITexture* TextureRHI, uint32 GPUIndex)
{
}

void FWebRHI::RHIReadSurfaceFloatData(FRHITexture* TextureRHI, FIntRect Rect, TArray<FFloat16Color>& OutData, ECubeFace CubeFace, int32 ArrayIndex, int32 MipIndex)
{
	const EPixelFormat Format = TextureRHI->GetFormat();
	const uint32 Slice = TextureRHI->GetDesc().IsTextureCube() ? uint32(CubeFace) + 6 * ArrayIndex : ArrayIndex;
	TArray<uint8> Bytes;
	uint32 BytesPerRow = 0;
	ReadTexture(TextureRHI, MipIndex, Slice, Rect, 1, Bytes, BytesPerRow);
	if (Bytes.IsEmpty())
	{
		OutData.Empty();
		return;
	}

	const uint32 Width = uint32(Rect.Width());
	const uint32 Height = uint32(Rect.Height());
	const uint32 TexelBytes = GetBytesPerBlock(FWebRHITexture::Cast(TextureRHI)->Gpu->Format);
	OutData.SetNumUninitialized(Width * Height);
	for (uint32 Y = 0; Y < Height; ++Y)
	{
		for (uint32 X = 0; X < Width; ++X)
		{
			const uint8* Texel = Bytes.GetData() + uint64(Y) * BytesPerRow + X * TexelBytes;
			if (Format == PF_FloatRGBA)
			{
				OutData[Y * Width + X] = *reinterpret_cast<const FFloat16Color*>(Texel);
				continue;
			}

			const TOptional<FLinearColor> Color = DecodeTexel(Format, Texel);
			if (!Color)
			{
				OutData.Empty();
				return;
			}

			OutData[Y * Width + X] = FFloat16Color(*Color);
		}
	}
}

void FWebRHI::RHIRead3DSurfaceFloatData(FRHITexture* TextureRHI, FIntRect Rect, FIntPoint ZMinMax, TArray<FFloat16Color>& OutData)
{
	const EPixelFormat Format = TextureRHI->GetFormat();
	const uint32 Depth = uint32(ZMinMax.Y - ZMinMax.X);
	TArray<uint8> Bytes;
	uint32 BytesPerRow = 0;
	ReadTexture(TextureRHI, 0, ZMinMax.X, Rect, Depth, Bytes, BytesPerRow);
	if (Bytes.IsEmpty())
	{
		OutData.Empty();
		return;
	}

	const uint32 Width = uint32(Rect.Width());
	const uint32 Height = uint32(Rect.Height());
	const uint32 TexelBytes = GetBytesPerBlock(FWebRHITexture::Cast(TextureRHI)->Gpu->Format);
	OutData.SetNumUninitialized(Width * Height * Depth);
	for (uint32 Z = 0; Z < Depth; ++Z)
	{
		for (uint32 Y = 0; Y < Height; ++Y)
		{
			for (uint32 X = 0; X < Width; ++X)
			{
				const uint8* Texel = Bytes.GetData() + (uint64(Z) * Height + Y) * BytesPerRow + X * TexelBytes;
				if (Format == PF_FloatRGBA)
				{
					OutData[(Z * Height + Y) * Width + X] = *reinterpret_cast<const FFloat16Color*>(Texel);
					continue;
				}

				const TOptional<FLinearColor> Color = DecodeTexel(Format, Texel);
				if (!Color)
				{
					OutData.Empty();
					return;
				}

				OutData[(Z * Height + Y) * Width + X] = FFloat16Color(*Color);
			}
		}
	}
}

FStagingBufferRHIRef FWebRHI::RHICreateStagingBuffer()
{
	return new FWebRHIStagingBuffer();
}

void* FWebRHI::RHILockStagingBuffer(FRHIStagingBuffer* StagingBufferRHI, FRHIGPUFence* FenceRHI, uint32 Offset, uint32 SizeRHI)
{
	FWebRHIStagingBuffer* Staging = static_cast<FWebRHIStagingBuffer*>(StagingBufferRHI);
	if (!Staging->Gpu)
	{
		return nullptr;
	}
	if (void* Shadowed = Staging->LockShadow(Offset, SizeRHI))
	{
		return Shadowed;
	}

	if (Staging->Gpu->Shadow)
	{
		// Submitted copies map the buffer themselves: wait for them instead of mapping it a second time
		GetExecutor().EnqueueAsyncAndWait([Shadow = Staging->Gpu->Shadow](FWebRHIExecutor::FDone&& Done)
		{
			if (Shadow->NumPendingReads == 0)
			{
				Done();
			}
			else
			{
				Shadow->Waiters.Add(MoveTemp(Done));
			}
		});
		return Staging->LockShadow(Offset, SizeRHI);
	}

	Staging->Mapped.SetNumUninitialized(Offset + SizeRHI);
	bool bMapped = false;
	GetExecutor().EnqueueAsyncAndWait([Gpu = Staging->Gpu, Offset, Lead = Staging->Lead, SizeRHI, Data = Staging->Mapped.GetData(), &bMapped](FWebRHIExecutor::FDone&& Done)
	{
		MapAndReadAsync(Gpu->Handle, Lead + Offset, SizeRHI, Data + Offset, [Done = MoveTemp(Done), &bMapped](bool bWasMapped) mutable
		{
			bMapped = bWasMapped;
			Done();
		});
	});

	if (!bMapped)
	{
		Staging->Mapped.Reset();
		return nullptr;
	}

	return Staging->Mapped.GetData() + Offset;
}

void FWebRHI::RHIUnlockStagingBuffer(FRHIStagingBuffer* StagingBuffer)
{
}

FGPUFenceRHIRef FWebRHI::RHICreateGPUFence(const FName& Name)
{
	return new FWebRHIGPUFence(Name);
}

FWebRHIGPUFence::FWebRHIGPUFence(FName Name)
	: FRHIGPUFence(Name)
{
	Gpu = new FWebGpuFence();
}

FWebRHIGPUFence::~FWebRHIGPUFence()
{
	DeleteOnExecutor(Gpu);
}

void FWebRHIGPUFence::Clear()
{
	++Gpu->Generation;
	Gpu->Serial = MAX_uint64;
}

void FWebRHI::RHIWriteGPUFence_TopOfPipe(FRHICommandListBase& RHICmdList, FRHIGPUFence* FenceRHI)
{
	FWebRHIGPUFence* Fence = static_cast<FWebRHIGPUFence*>(FenceRHI);
	Fence->Clear();
	const uint64 Generation = Fence->Gpu->Generation.load();

	Fence->NumPendingWriteCommands.Increment();
	RHICmdList.EnqueueLambda([Fence, Generation](FRHICommandListBase& ExecutingCmdList)
	{
		FWebRHICommandContext& Context = static_cast<FWebRHICommandContext&>(ExecutingCmdList.GetComputeContext().GetLowestLevelContext());
		Context.RecordWriteFence(Fence->Gpu, Generation);
		Fence->NumPendingWriteCommands.Decrement();
	});
}

bool FWebRHIGPUFence::Poll() const
{
	const uint64 Serial = Gpu->Serial.load();
	return Serial != MAX_uint64 && GetQueue().GetCompletedSerial() >= Serial && Gpu->Reads->Pending == 0;
}

// Waits for the fence's own submission, not for all work recorded since (CL 60255244)
void FWebRHIGPUFence::Wait(FRHICommandListImmediate& RHICmdList, FRHIGPUMask GPUMask) const
{
	if (Gpu->Serial.load() == MAX_uint64)
	{
		RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
	}
	if (Poll())
	{
		return;
	}
	// Serial is read on the executor: the replay that writes it runs there first
	GetExecutor().EnqueueAsyncAndWait([Fence = Gpu](FWebRHIExecutor::FDone&& Done)
	{
		const uint64 Serial = Fence->Serial.load();
		if (Serial == MAX_uint64)
		{
			Done();
			return;
		}

		GetQueue().OnCompleted(Serial, [Reads = Fence->Reads, Done = MoveTemp(Done)]() mutable
		{
			if (Reads->Pending == 0)
			{
				Done();
			}
			else
			{
				Reads->Waiters.Add(MoveTemp(Done));
			}
		});
	});
}

FWebRHIRenderQuery::FWebRHIRenderQuery(ERenderQueryType Type)
{
	Gpu = new FWebGpuQuery();
	Gpu->Type = Type;
}

FWebRHIRenderQuery::~FWebRHIRenderQuery()
{
	GetExecutor().Enqueue([Query = Gpu]()
	{
		Query->bReleased = true;
		if (Query->PendingReadbacks == 0)
		{
			delete Query;
		}
	});
}

FRenderQueryRHIRef FWebRHI::RHICreateRenderQuery(ERenderQueryType QueryType)
{
	checkf(QueryType == RQT_Occlusion, TEXT("WebRHI reports no timestamp queries (GSupportsTimestampRenderQueries is false)"));
	return new FWebRHIRenderQuery(QueryType);
}

void FWebRHI::RHIBeginRenderQuery_TopOfPipe(FRHICommandListBase& RHICmdList, FRHIRenderQuery* RenderQuery)
{
	FWebGpuQuery* Query = static_cast<FWebRHIRenderQuery*>(RenderQuery)->Gpu;
	const uint64 Generation = ++Query->Generation;
	RHICmdList.EnqueueLambda([Query, Generation](FRHICommandListBase& ExecutingCmdList)
	{
		FWebRHICommandContext::Get(ExecutingCmdList).RecordBeginQuery(Query, Generation);
	});
}

bool FWebRHI::RHIGetRenderQueryResult(FRHIRenderQuery* RenderQuery, uint64& OutResult, bool bWait, uint32 GPUIndex)
{
	FWebGpuQuery* Query = static_cast<FWebRHIRenderQuery*>(RenderQuery)->Gpu;
	if (!Query->IsReady() && bWait)
	{
		if (!Query->IsSubmitted() && IsInRenderingThread())
		{
			FRHICommandListImmediate::Get().ImmediateFlush(EImmediateFlushType::FlushRHIThread);
		}
		GetExecutor().EnqueueAsyncAndWait([Query](FWebRHIExecutor::FDone&& Done)
		{
			if (Query->IsReady() || !Query->IsSubmitted())
			{
				Done();
			}
			else
			{
				Query->Waiters.Add(MoveTemp(Done));
			}
		});
	}

	if (!Query->IsReady())
	{
		return false;
	}

	OutResult = Query->Result.load();
	return true;
}

#if PLATFORM_SUPPORTS_VIRTUAL_TEXTURES
void FWebRHI::RHIVirtualTextureSetFirstMipInMemory(FRHICommandListImmediate& RHICmdList, FRHITexture* Texture, uint32 FirstMip)
{
	WEBRHI_NOT_IMPLEMENTED();
}

void FWebRHI::RHIVirtualTextureSetFirstMipVisible(FRHICommandListImmediate& RHICmdList, FRHITexture* Texture, uint32 FirstMip)
{
	WEBRHI_NOT_IMPLEMENTED();
}
#endif
