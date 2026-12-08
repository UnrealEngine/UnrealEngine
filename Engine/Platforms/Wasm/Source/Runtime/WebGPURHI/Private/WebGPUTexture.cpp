// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"
#include "Math/UnrealMath.h"
#include "HAL/LowLevelMemStats.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"
#include "RHICoreTextureInitializer.h"
#include "RHITextureUtils.h"

FWebGPUTexture::FWebGPUTexture(wgpu::Surface Surface, const FRHITextureCreateDesc& InDesc)
	: FRHITexture(InDesc)
	, bNeedsDestroyTexture(false)
	, DebugName(InDesc.DebugName)
{
	wgpu::SurfaceTexture SurfaceTexture = {};
	Surface.GetCurrentTexture(&SurfaceTexture);
	Texture = SurfaceTexture.texture;
	TextureView = Texture.CreateView();
	TextureViewDimension = wgpu::TextureViewDimension::e2D;
}

FWebGPUTexture::FWebGPUTexture(const FRHITextureCreateDesc& InDesc)
	: FRHITexture(InDesc)
	, bNeedsDestroyTexture(true)
	, DebugName(InDesc.DebugName)
{
	FIntVector Size = InDesc.GetSize();
	bIsRenderTarget = EnumHasAnyFlags(InDesc.Flags, TexCreate_RenderTargetable | TexCreate_ResolveTargetable |
		TexCreate_Presentable | TexCreate_DepthStencilTargetable | TexCreate_DepthStencilResolveTarget);
	bIsDepthStencil = EnumHasAnyFlags(InDesc.Flags, TexCreate_DepthStencilTargetable | TexCreate_DepthStencilResolveTarget);
	bHasStencil = bIsDepthStencil && InDesc.Format == PF_DepthStencil;
	
	// what are cubemaps?
	bool bIs3DTexture = InDesc.IsTexture3D();
	int LayerMult = InDesc.IsTextureCube() ? 6 : 1;

	wgpu::TextureDescriptor TexDesc{};
	TexDesc.label = DebugName.Get();
	if (bIsRenderTarget)
	{
		TexDesc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::RenderAttachment;
	}
	else
	{
		TexDesc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
	}
	TexDesc.dimension = bIs3DTexture ? wgpu::TextureDimension::e3D : wgpu::TextureDimension::e2D;
	TexDesc.size = { (uint32)Size.X, (uint32)Size.Y, (uint32)Size.Z * LayerMult };
	TexDesc.format = (wgpu::TextureFormat)GPixelFormats[InDesc.Format].PlatformFormat;
	TexDesc.mipLevelCount = InDesc.NumMips;
	TexDesc.sampleCount = InDesc.NumSamples;
	// huh?
	TexDesc.viewFormatCount = 0;
	TexDesc.viewFormats = nullptr;

	Texture = WebGPUGlobals.Device.CreateTexture(&TexDesc);

	wgpu::TextureViewDescriptor ViewDesc;
	ViewDesc.label = TexDesc.label;
	ViewDesc.format = TexDesc.format;
	switch (InDesc.Dimension)
	{
		default: checkNoEntry();
		case ETextureDimension::Texture2D:			ViewDesc.dimension = wgpu::TextureViewDimension::e2D;		break;
		case ETextureDimension::Texture2DArray:		ViewDesc.dimension = wgpu::TextureViewDimension::e2DArray;	break;
		case ETextureDimension::Texture3D:			ViewDesc.dimension = wgpu::TextureViewDimension::e3D;		break;
		case ETextureDimension::TextureCube:		ViewDesc.dimension = wgpu::TextureViewDimension::Cube; 		break;
		case ETextureDimension::TextureCubeArray:	ViewDesc.dimension = wgpu::TextureViewDimension::CubeArray;	break;
	}
	ViewDesc.baseMipLevel = 0;
	ViewDesc.mipLevelCount = TexDesc.mipLevelCount;
	ViewDesc.baseArrayLayer = 0;
	ViewDesc.arrayLayerCount = InDesc.ArraySize * LayerMult;
	// this is used to have depth only or stencil only
	ViewDesc.aspect = wgpu::TextureAspect::Undefined;
	if (bIsDepthStencil)
	{
		ViewDesc.aspect = bHasStencil ? wgpu::TextureAspect::All : wgpu::TextureAspect::DepthOnly;
	}

	TextureView = Texture.CreateView(&ViewDesc);
	TextureViewDimension = ViewDesc.dimension;


	//printf("CREATE TEXTURE:: %p->%p\n", this, this->TextureView.Get());
	//printf("  -> name: %s\n", this->DebugName.Get());

}

FWebGPUTexture::~FWebGPUTexture()
{
	if (bNeedsDestroyTexture)
	{
		WebGPUGlobals.TexturesToDelete[WebGPUGlobals.FrameNum & 3].Add(Texture);
	}
}

void* FWebGPUTexture::Lock(uint32 MipIndex, uint32 ArrayIndex, EResourceLockMode LockMode, uint32& DestStride, uint64* OutLockedByteCount)
{
	const EPixelFormat PixelFormat = GetFormat();
	const int MipWidth = FMath::Max(1u, Texture.GetWidth() >> MipIndex);
	const int MipHeight = FMath::Max(1u, Texture.GetHeight() >> MipIndex);
	const uint32 BlockSizeX = GPixelFormats[PixelFormat].BlockSizeX;
	const uint32 BlockSizeY = GPixelFormats[PixelFormat].BlockSizeY;
	const uint32 BlockBytes = GPixelFormats[PixelFormat].BlockBytes;
	const uint32 NumBlocksX = (MipWidth + BlockSizeX - 1) / BlockSizeX;
	const uint32 NumBlocksY = (MipHeight + BlockSizeY - 1) / BlockSizeY;

	DestStride = NumBlocksX * BlockBytes;
	uint64 OutSize = NumBlocksY * DestStride;
	if (OutLockedByteCount)
	{
		*OutLockedByteCount = OutSize;
	}

	void*& LockedMipMemory = LockedMipsTracker.Lock(MipIndex, ArrayIndex);
	LockedMipMemory = FMemory::Malloc(OutSize);
	return LockedMipMemory;
}

void FWebGPUTexture::Unlock(uint32 MipIndex, uint32 ArrayIndex)
{
	// find the Locked buffer
	void* LockedMipMemory = LockedMipsTracker.Unlock(MipIndex, ArrayIndex);
	// upload to GPU
	UploadMips(MipIndex, 1, &LockedMipMemory);
	// and finally toss it - can we toss it already?
	// @todo webgpu - need to delay free this
	// FMemory::Free(LockedMipMemory);
}

void FWebGPUTexture::UploadMips(int FirstMip, int NumMips, void** MipData)
{
	const EPixelFormat PixelFormat = GetFormat();
	const uint32 BlockSizeX = GPixelFormats[PixelFormat].BlockSizeX;
	const uint32 BlockSizeY = GPixelFormats[PixelFormat].BlockSizeY;
	const uint32 BlockBytes = GPixelFormats[PixelFormat].BlockBytes;
		
	wgpu::TexelCopyTextureInfo Dest;
	Dest.texture = Texture;
	Dest.aspect = wgpu::TextureAspect::All;

	wgpu::TexelCopyBufferLayout Src;
	Src.offset = 0;
	for (int MipIndex = FirstMip; MipIndex < FirstMip + NumMips; MipIndex++)
	{
		const int MipWidth = FMath::Max(1u, Texture.GetWidth() >> MipIndex);
		const int MipHeight = FMath::Max(1u, Texture.GetHeight() >> MipIndex);
		const uint32 NumBlocksX = (MipWidth + BlockSizeX - 1) / BlockSizeX;
		const uint32 NumBlocksY = (MipHeight + BlockSizeY - 1) / BlockSizeY;

		Dest.mipLevel = MipIndex;
		Dest.origin = { 0, 0, 0 };

		Src.bytesPerRow = NumBlocksX * BlockBytes;
		Src.rowsPerImage = MipHeight;
		
		
		int MipSizeInBytes = NumBlocksX * NumBlocksY * BlockBytes;
		wgpu::Extent3D Size = { Align(MipWidth, BlockSizeX), Align(MipHeight, BlockSizeY), 1 };
		WebGPUGlobals.Queue.WriteTexture(&Dest, MipData[MipIndex - FirstMip], MipSizeInBytes, &Src, &Size);
	}
}

FRHITextureInitializer FWebGPURHI::RHICreateTextureInitializer(FRHICommandListBase& RHICmdList, const FRHITextureCreateDesc& CreateDesc)
{
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateDesc.OwnerName, ELLMTagSet::Assets);
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateDesc.GetTraceClassName(), ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_SCOPE_ASSET_FNAME(CreateDesc.DebugName, CreateDesc.GetTraceClassName(), CreateDesc.OwnerName);

	if (CreateDesc.InitAction == ERHITextureInitAction::Default)
	{
		return UE::RHICore::FDefaultTextureInitializer(RHICmdList, new FWebGPUTexture(CreateDesc));
	}

	if (CreateDesc.InitAction == ERHITextureInitAction::BulkData)
	{
		check(CreateDesc.BulkData);

		FWebGPUTexture* Texture = new FWebGPUTexture(CreateDesc);

		wgpu::TexelCopyTextureInfo Destination{};
		Destination.texture = Texture->Texture;
		Destination.mipLevel = 0;
		Destination.origin = { 0, 0, 0 };
		Destination.aspect = wgpu::TextureAspect::All;

		const EPixelFormat Format = Texture->GetDesc().Format;
		const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;

		wgpu::TexelCopyBufferLayout Source{};
		Source.offset = 0;
		Source.bytesPerRow = Texture->Texture.GetWidth() * BlockBytes;
		Source.rowsPerImage = Texture->Texture.GetHeight();

		wgpu::Extent3D TexSize = { Texture->Texture.GetWidth(), Texture->Texture.GetHeight(), 1};

		WebGPUGlobals.Queue.WriteTexture(
			&Destination, 
			CreateDesc.BulkData->GetResourceBulkData(), 
			CreateDesc.BulkData->GetResourceBulkDataSize(), 
			&Source, 
			&TexSize
		);

		// Discard the bulk data's contents.
		CreateDesc.BulkData->Discard();

		return UE::RHICore::FDefaultTextureInitializer(RHICmdList, Texture);
	}

	if (CreateDesc.InitAction == ERHITextureInitAction::Initializer)
	{
		FWebGPUTexture* Texture = new FWebGPUTexture(CreateDesc);

		const uint64 UploadMemorySize = UE::RHITextureUtils::CalculateTextureSize(CreateDesc);
		void* UploadMemory = FMemory::Malloc(UploadMemorySize, 16);

		return UE::RHICore::FDefaultLayoutTextureInitializer(RHICmdList, Texture, UploadMemory, UploadMemorySize,
		[this, Texture = TRefCountPtr<FWebGPUTexture>(Texture), UploadMemory = UE::RHICore::FInitializerScopedMemory(UploadMemory), UploadMemorySize]
		(FRHICommandListBase& RHICmdList) mutable
		{
			const FRHITextureDesc Desc = Texture->GetDesc();
			Texture->UploadMips(0, Desc.NumMips, &UploadMemory.Pointer);

			return TRefCountPtr<FRHITexture>(Texture);
		});
	}

	return UE::RHICore::HandleUnknownTextureInitializerInitAction(RHICmdList, CreateDesc);
}

FTextureRHIRef FWebGPURHI::RHIAsyncCreateTexture2D(uint32 SizeX, uint32 SizeY, uint8 Format, uint32 NumMips, ETextureCreateFlags Flags, ERHIAccess InResourceState, void** InitialMipData, uint32 NumInitialMips, const TCHAR* DebugName, FGraphEventRef& OutCompletionEvent)
{
	const FRHITextureCreateDesc Desc =
		FRHITextureCreateDesc::Create2D(DebugName, SizeX, SizeY, (EPixelFormat)Format)
		.SetClearValue(FClearValueBinding::None)
		.SetFlags(Flags)
		.SetNumMips(NumMips)
		.SetInitialState(InResourceState);
	OutCompletionEvent = nullptr;

	FWebGPUTexture* Tex = new FWebGPUTexture(Desc);
	Tex->UploadMips(0, NumInitialMips, InitialMipData);
	return Tex;
}

static uint32 GetWebGpuResourceIndex(const FRHILockTextureArgs& Arguments)
{
	const FRHITextureDesc& Desc = Arguments.Texture->GetDesc();

	if (Desc.IsTextureCube())
	{
		return Arguments.FaceIndex + Arguments.ArrayIndex * 6;
	}

	if (Desc.IsTextureArray())
	{
		return Arguments.ArrayIndex;
	}

	return 0;
}

FRHILockTextureResult FWebGPURHI::RHILockTexture(FRHICommandListImmediate& RHICmdList, const FRHILockTextureArgs& Arguments)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FWebGPURHI_RHILockTexture_Flush);
	CSV_SCOPED_TIMING_STAT(RHITFlushes, FWebGPURHI_RHILockTexture);

	RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);

	FWebGPUTexture* Texture = ResourceCast(Arguments.Texture);
	const uint32 ResourceIndex = GetWebGpuResourceIndex(Arguments);

	FRHILockTextureResult Result{};
	Result.Data = Texture->Lock(Arguments.MipIndex, ResourceIndex, Arguments.LockMode, Result.Stride, &Result.ByteCount);

	return Result;
}

void FWebGPURHI::RHIUnlockTexture(FRHICommandListImmediate& RHICmdList, const FRHILockTextureArgs& Arguments)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FWebGPURHI_RHIUnlockTexture_Flush);
	CSV_SCOPED_TIMING_STAT(RHITFlushes, FWebGPURHI_RHIUnlockTexture);

	RHICmdList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);

	FWebGPUTexture* Texture = ResourceCast(Arguments.Texture);
	const uint32 ResourceIndex = GetWebGpuResourceIndex(Arguments);

	Texture->Unlock(Arguments.MipIndex, ResourceIndex);
}

void FWebGPURHI::RHIUpdateTexture2D(FRHICommandListBase&, FRHITexture* Texture, uint32 MipIndex, const struct FUpdateTextureRegion2D& UpdateRegion, uint32 SourcePitch, const uint8* SourceData)
{

}

void FWebGPURHI::RHIUpdateTexture3D(FRHICommandListBase&, FRHITexture* Texture, uint32 MipIndex, const struct FUpdateTextureRegion3D& UpdateRegion, uint32 SourceRowPitch, uint32 SourceDepthPitch, const uint8* SourceData)
{

}

void FWebGPURHI::RHICopyTexture(FRHITexture* SourceTexture, FRHITexture* DestTexture, const FRHICopyTextureInfo& CopyInfo)
{

}
