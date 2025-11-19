// Copyright Epic Games, Inc. All Rights Reserved.

#include "TmvMediaFrameMipTextureBuffer.h"

#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RHICommandList.h"
#include "TmvMediaLog.h"

DECLARE_GPU_STAT_NAMED(TmvConverter_AllocateTexture, TEXT("TmvConverter.AllocateTexture"));
DECLARE_GPU_STAT_NAMED(TmvConverter_UploadTextureRegions, TEXT("TmvConverter.UploadTextureRegions"));

FTmvMediaFrameMipTextureBuffer::FTmvMediaFrameMipTextureBuffer()
{
}

FTmvMediaFrameMipTextureBuffer::~FTmvMediaFrameMipTextureBuffer()
{
}

namespace UE::TmvConverterTextureBuffer::Private
{
	/**
	 * Pre-defined pixel format correspondence matrices matching memory layouts for packed components.
	 */
	namespace PixelFormatMatrices
	{
		constexpr EPixelFormat Skip = PF_Unknown;		// no DXGI/Hardware format exists (for any 3 bytes per component or 8 bits float).
		constexpr EPixelFormat Missing = PF_Unknown;	// No PF defined in UE, but exists in DXGI.
	
		/**
		 * Matrix of float pixel formats.
		 * Row: Number of Components, Column: Number of Bytes Per Components
		 */
		static const EPixelFormat FloatPixelFormats[4][4] =
		{
			/* 1 component(s) */ {Skip, PF_R16F, Skip, PF_R32_FLOAT},
			/* 2 component(s) */ {Skip, PF_G16R16F, Skip, PF_G32R32F},	// Remark: GR instead of RG. @todo Will need shader swizzle.
			/* 3 component(s) */ {Skip, Skip, Skip, PF_R32G32B32F},		// No packed 24 or 48 bits format exits.
			/* 4 component(s) */ {Skip, PF_FloatRGBA, Skip, Missing}
		};

		/**
		 * Matrix of normalized integer pixel formats.
		 * Row: Number of Components, Column: Number of Bytes Per Components
		 */
		static const EPixelFormat NormPixelFormats[4][4] =
		{
			// Note: all 32 bits formats are missing. Not commonly used for video formats (yet).
			/* 1 component(s) */ {PF_G8, PF_G16, Skip, Missing},
			/* 2 component(s) */ {PF_R8G8, PF_G16R16, Skip, Missing},
			/* 3 component(s) */ {Skip, Skip, Skip, Missing},			// No packed 24 or 48 bits format exits.
			/* 4 component(s) */ {PF_R8G8B8A8, PF_R16G16B16A16_UNORM, Skip, Missing}
		};

		/**
		 * Matrix of integer pixel formats.
		 * Row: Number of Components, Column: Number of Bytes Per Components
		 * @remark Can only be used in UAV for compute shaders. (todo)
		 */
		static const EPixelFormat IntPixelFormats[4][4] =
		{
			/* 1 component(s) */ {PF_R8_UINT, PF_R16_UINT, Skip, PF_R32_UINT},
			/* 2 component(s) */ {PF_R8G8_UINT, PF_R16G16_UINT, Skip, PF_R32G32_UINT},
			/* 3 component(s) */ {Skip, Skip, Skip, PF_R32G32B32_UINT},	// No packed 24 or 48 bits format exits.
			/* 4 component(s) */ {PF_R8G8B8A8_UINT, PF_R16G16B16A16_UINT, Skip, PF_R32G32B32A32_UINT}
		};
		
		EPixelFormat LookupPixelFormat(ETmvMediaFrameComponentType Type, bool bInNormalized, int32 ComponentIndex, int32 ComponentSizeIndex)
		{
			if (Type == ETmvMediaFrameComponentType::Float)
			{
				return FloatPixelFormats[ComponentIndex][ComponentSizeIndex];
			}

			if (bInNormalized)
			{
				// For Pixel shaders, we can only use UNORM formats. Note that all 32 bits formats are missing.
				return NormPixelFormats[ComponentIndex][ComponentSizeIndex];
			}

			// For Compute shaders, we can use _UINT. This is the most complete set of formats.
			return IntPixelFormats[ComponentIndex][ComponentSizeIndex];
		}
	}

	EPixelFormat GetPackedPlanePixelFormat(const FTmvMediaFramePlaneInfo& InPlaneInfo, bool bInNormalized)
	{
		check(InPlaneInfo.ComponentLayout == ETmvMediaFrameComponentLayout::Packed);

		if (InPlaneInfo.NumComponents < 1 || InPlaneInfo.NumComponents > 4)
		{
			UE_LOG(LogTmvMedia, Verbose, TEXT("GetPackedPlanePixelFormat: Invalid Number of Components: %d, should be in [1,4]."), InPlaneInfo.NumComponents);
			return PF_Unknown;
		}

		const int32 BytesPerComponent = InPlaneInfo.GetBytesPerComponent();
		
		if (BytesPerComponent < 1 || BytesPerComponent > 4)
		{
			UE_LOG(LogTmvMedia, Verbose, TEXT("GetPackedPlanePixelFormat: Invalid Number of bytes per components: %d, should be in [1,4]."), BytesPerComponent);
			return PF_Unknown;
		}

		return PixelFormatMatrices::LookupPixelFormat(InPlaneInfo.Type, bInNormalized, InPlaneInfo.NumComponents - 1, BytesPerComponent - 1);
	}

	EPixelFormat GetInterleavedPlanePixelFormat(const FTmvMediaFramePlaneInfo& InPlaneInfo, bool bInNormalized)
	{
		check(InPlaneInfo.ComponentLayout == ETmvMediaFrameComponentLayout::Interleaved);

		const int32 BytesPerComponent = InPlaneInfo.GetBytesPerComponent();
		
		if (BytesPerComponent < 1 || BytesPerComponent > 4)
		{
			UE_LOG(LogTmvMedia, Verbose, TEXT("GetInterleavedPlanePixelFormat: Invalid Number of bytes per components: %d, should be in [1,4]."), BytesPerComponent);
			return PF_Unknown;
		}

		// If the plane is interleaved, the format is going to be that of a single component, but we will allocate more pixels.
		constexpr int32 ComponentIndex = 0;		
		return PixelFormatMatrices::LookupPixelFormat(InPlaneInfo.Type, bInNormalized, ComponentIndex, BytesPerComponent - 1);
	}

	/**
	 * Get the packed pixel format exactly matching the plane's memory layout.
	 * Mostly support 1, 2 and 4 component(s) packed formats. Mainly validated against DXGI formats.
	 * @param InPlaneInfo Plane configuration
	 * @param bInNormalized In case of an integer format indicate if the format should be normalized or not.
	 * @return Request pixel format if supported, PF_Unknown if not.
	 */
	EPixelFormat GetPlanePixelFormat(const FTmvMediaFramePlaneInfo& InPlaneInfo, bool bInNormalized)
	{
		switch (InPlaneInfo.ComponentLayout)
		{
		case ETmvMediaFrameComponentLayout::Packed:
			return GetPackedPlanePixelFormat(InPlaneInfo, bInNormalized);
		case ETmvMediaFrameComponentLayout::Interleaved:
			return GetInterleavedPlanePixelFormat(InPlaneInfo, bInNormalized);
		default:
			return PF_Unknown;
		}
	}

	/**
	 * Calculate the extent of a texture for the given plane.
	 * @remark supports interleaved layouts through emulation with a single component texture.
	 * @param InPlaneInfo Plane info 
	 * @return For packed planes, it returns directly the plane extent. For interleaved layouts, it returns
	 * an adjusted extent for a single component texture that emulated an interleaved layout.
	 */
	FIntPoint GetPlaneTextureExtent(const FTmvMediaFramePlaneInfo& InPlaneInfo)
	{
		if (InPlaneInfo.ComponentLayout == ETmvMediaFrameComponentLayout::Packed)
		{
			return FIntPoint(InPlaneInfo.Width, InPlaneInfo.Height);
		}

		// For interleaved component layouts, we need to do a bit of math to
		// figure out what should be the extent of the texture. (WIP)
		const int32 BytesPerComponent = InPlaneInfo.GetBytesPerComponent();
		int32 ComponentStride = InPlaneInfo.Width * BytesPerComponent;	// no padding
		int32 ComponentStrideWithPadding = InPlaneInfo.Stride / InPlaneInfo.NumComponents;
		int32 ComponentPadding = ComponentStrideWithPadding - ComponentStride;
		
		// To match the memory layout, we have to include the horizontal padding between all the components but the last.
		// The shader will have to account for the padding offset when sampling the components.
		return FIntPoint((InPlaneInfo.Stride - ComponentPadding) / BytesPerComponent, InPlaneInfo.Height);
	}

	/**
	 * Compares the plane descriptors and determines if they would produce the same texture format.
	 * This is used for recycling buffers.
	 */
	bool WouldPlaneTexturesBeCompatible(const FTmvMediaFramePlaneInfo& InPlaneInfo0, const FTmvMediaFramePlaneInfo& InPlaneInfo1)
	{
		if (GetPlaneTextureExtent(InPlaneInfo0) != GetPlaneTextureExtent(InPlaneInfo1))
		{
			return false;
		}
		if (GetPlanePixelFormat(InPlaneInfo0, /*Normalized*/ true) != GetPlanePixelFormat(InPlaneInfo1, /*Normalized*/ true))
		{
			return false;
		}
		return true;
	}

	/**
	 * Indicate if the format is out of order, GR instead of RG, indicate shader should swizzle
	 * the components back in the correct order.
	 */
	bool ShouldShaderSwizzleComponents(EPixelFormat InPixelFormat)
	{
		PRAGMA_DISABLE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS;
		switch (InPixelFormat)
		{
		case PF_G16R16:
		case PF_G16R16F:
		case PF_G32R32F:
			return true;
		}
		PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS;
		return false;
	}

	const TCHAR* ToString(ETmvMediaFrameComponentLayout InLayout)
	{
		switch (InLayout)
		{
		case ETmvMediaFrameComponentLayout::Packed:
			return TEXT("Packed");
		case ETmvMediaFrameComponentLayout::Interleaved:
			return TEXT("Interleaved");
		default:
			return TEXT("Unknown");
		}
	}

	FString GetFormatInfoForLogs(const FTmvMediaFramePlaneInfo& InPlaneInfo)
	{
		return FString::Printf(TEXT("Components: %d, Component Size: %d bytes (%d bits), Layout: %s"),
			InPlaneInfo.NumComponents, InPlaneInfo.GetBytesPerComponent(), InPlaneInfo.BitDepth, ToString(InPlaneInfo.ComponentLayout));
	}

	struct FBufferRegion
	{
		FIntPoint Offset;
		FIntPoint Size;
	};
	
	TArray<FBufferRegion> CalculateBufferRegionsToCopy(const FTmvMediaFrameMipInfo& InTmvMipInfo, TConstArrayView<FIntRect> InTileRegions)
	{
		FIntPoint TileSize(InTmvMipInfo.TileWidth, InTmvMipInfo.TileHeight);
		TArray<FBufferRegion> BufferRegionsToCopy;
		BufferRegionsToCopy.Reserve(InTileRegions.Num());
		for (const FIntRect& TileRegion : InTileRegions)
		{
			// For a planar buffer, the regions are rectangles.
			FIntPoint StartRegion = TileRegion.Min * TileSize;
			FIntPoint EndRegion = TileRegion.Max * TileSize;
			StartRegion.X = FMath::Clamp(StartRegion.X, 0, InTmvMipInfo.Width);
			StartRegion.Y = FMath::Clamp(StartRegion.Y, 0, InTmvMipInfo.Height);
			EndRegion.X = FMath::Clamp(EndRegion.X, 0, InTmvMipInfo.Width);
			EndRegion.Y = FMath::Clamp(EndRegion.Y, 0, InTmvMipInfo.Height);
			BufferRegionsToCopy.Add({StartRegion, EndRegion - StartRegion});
		}
		return BufferRegionsToCopy;
	}

	FUpdateTextureRegion2D CalculateTextureRegion(const FIntPoint& InOffset, const FIntPoint& InSize, const FTmvMediaFramePlaneInfo& InPlaneInfo)
	{
		// Convert in the size for the current plane.
		const int32 WidthRatio = InPlaneInfo.WidthRatio != 0 ? InPlaneInfo.WidthRatio : 1;
		const int32 HeightRatio = InPlaneInfo.HeightRatio != 0 ? InPlaneInfo.HeightRatio : 1;
		const int32 StartX = FMath::Clamp(InOffset.X / WidthRatio, 0, InPlaneInfo.Width);
		const int32 StartY = FMath::Clamp(InOffset.Y / HeightRatio, 0, InPlaneInfo.Height);
		const int32 EndX = FMath::Clamp((InOffset.X + InSize.X) / WidthRatio, 0, InPlaneInfo.Width);
		const int32 EndY = FMath::Clamp((InOffset.Y + InSize.Y) / HeightRatio, 0, InPlaneInfo.Height);
		return FUpdateTextureRegion2D(StartX, StartY, StartX, StartY, EndX - StartX, EndY - StartY);
	}
}

bool FTmvMediaFrameMipTextureBuffer::RequestAllocation(const FTmvMediaFrameMipInfo& InMipInfo)
{
	using namespace UE::TmvConverterTextureBuffer::Private;

	MipInfo = InMipInfo;
	AllocatedBufferSize = InMipInfo.GetMemorySizeInBytes();

	PlaneBuffers.Reset();
	PlaneBuffers.Reserve(InMipInfo.Planes.Num());

	TArray<TSharedPtr<FPlaneTextureResource>> NewPlaneTextures;
	NewPlaneTextures.Reserve(InMipInfo.Planes.Num());

	for (const FTmvMediaFramePlaneInfo& PlaneInfo : InMipInfo.Planes)
	{
		// @todo: support interleaved layouts.
		if (PlaneInfo.ComponentLayout == ETmvMediaFrameComponentLayout::Interleaved)
		{
			UE_LOG(LogTmvMedia, Verbose, TEXT("Failed to allocate a texture for plane: interleaved layouts are not implemented yet."));
			return false;
		}
		
		// Allocate cpu texture buffer - note that CPU buffer is the expected memory size for the decoder.
		const uint64 CpuBufferSize = static_cast<uint64>(PlaneInfo.Stride) * static_cast<uint64>(PlaneInfo.NumLines);

		TSharedPtr<FPlaneTextureBuffer> NewPlaneBuffer = MakeShared<FPlaneTextureBuffer>();
		NewPlaneBuffer->Buffer.SetNum(CpuBufferSize);
		NewPlaneBuffer->Pitch = PlaneInfo.Stride;
		PlaneBuffers.Add(NewPlaneBuffer);

		TSharedPtr<FPlaneTextureResource> NewPlaneTexture = MakeShared<FPlaneTextureResource>();
		NewPlaneTexture->Info = PlaneInfo;
		// While we may have pixel format, it may not be supported, we will only know on the render thread when trying to allocate the texture.
		NewPlaneTexture->PixelFormat = GetPlanePixelFormat(PlaneInfo, /*Normalized*/ true);

		if (NewPlaneTexture->PixelFormat == PF_Unknown)
		{
			UE_LOG(LogTmvMedia, Verbose,
				TEXT("Failed to allocate a texture for plane: no defined pixel format can accomodate the plane layout: %s."),
				*GetFormatInfoForLogs(PlaneInfo));
			return false;
		}

		// Further validate if the platform supports the format.
		if (!GPixelFormats[NewPlaneTexture->PixelFormat].Supported)
		{
			UE_LOG(LogTmvMedia, Verbose,
				TEXT("Failed to allocate a texture for plane: requested pixel format \"%s\" is not supported on platform."),
				GPixelFormats[NewPlaneTexture->PixelFormat].Name);
			return false;
		}

		// This is not implemented yet. We might need to swizzle the components.
		if (ShouldShaderSwizzleComponents(NewPlaneTexture->PixelFormat))
		{
			// Not yet implemented, issue a diagnostic log about it.
			// @todo change this to a warning when better log/error handling per play session is in place.
			UE_LOG(LogTmvMedia, Verbose, TEXT("Requested pixel format for texture plane would require a component swizzle but it is not implemented in shader."));
		}

		NewPlaneTexture->CpuBuffer = NewPlaneBuffer;
		NewPlaneTextures.Add(NewPlaneTexture);
	}

	// Allocate gpu texture
	ENQUEUE_RENDER_COMMAND(CreateTmvPooledTextureBuffer)([this, NewPlaneTextures](FRHICommandListImmediate& RHICmdList)
		{
			const static FLazyName ClassName(TEXT("FPlaneTextureResource"));
			for (const TSharedPtr<FPlaneTextureResource>& PlaneTexture : NewPlaneTextures)
			{
				const FRHITextureCreateDesc TextureDesc =
					FRHITextureCreateDesc::Create2D(TEXT("TmvPlaneTextureResource"))
					.SetExtent(GetPlaneTextureExtent(PlaneTexture->Info))
					.SetFormat(PlaneTexture->PixelFormat)
					.SetNumMips(1)
					.SetFlags(TexCreate_None | ETextureCreateFlags::ShaderResource)
					.SetInitialState(ERHIAccess::SRVMask)
					.SetClearValue(FClearValueBinding(FLinearColor::Black))
					.SetClassName(ClassName);

				PlaneTexture->Texture = RHICmdList.CreateTexture(TextureDesc);

				if (PlaneTexture->Texture)
				{
					PlaneTexture->Texture->SetName(TEXT("TmvPlaneTextureResource"));

					const FRHIViewDesc::FTextureSRV::FInitializer SrvDesc =
						FRHIViewDesc::CreateTextureSRV()
					    .SetDimensionFromTexture(PlaneTexture->Texture)
					    .SetFormat(PlaneTexture->PixelFormat);

					PlaneTexture->ShaderResourceView = RHICmdList.CreateShaderResourceView(PlaneTexture->Texture, SrvDesc);
				}
				else
				{
					UE_LOG(LogTmvMedia, Verbose, TEXT("Failed to allocate a texture for plane. The format is probably not supported on the platform."));
				}
			}
			PlaneTexturesRT = NewPlaneTextures;
	});
	return true;
}

void FTmvMediaFrameMipTextureBuffer::WaitAllocation()
{
	// No need to wait for the render thread since the plane buffers are on the cpu.
}

bool FTmvMediaFrameMipTextureBuffer::TryUpdateMipInfo(const FTmvMediaFrameMipInfo& InMipInfo)
{
	using namespace UE::TmvConverterTextureBuffer::Private;

	if (MipInfo.Layout != InMipInfo.Layout || MipInfo.Planes.Num() != InMipInfo.Planes.Num())
	{
		return false;
	}

	// Compare plane compatibility: memory and format.
	for (int32 PlaneIndex = 0; PlaneIndex < MipInfo.Planes.Num(); PlaneIndex++)
	{
		if (!WouldPlaneTexturesBeCompatible(MipInfo.Planes[PlaneIndex], InMipInfo.Planes[PlaneIndex]))
		{
			return false;
		}
	}

	// Memory layouts and formats should be compatible, so we can override.
	MipInfo = InMipInfo;
	return true;
}

void* FTmvMediaFrameMipTextureBuffer::GetMappedBuffer()
{
	// todo: if needed the plane buffers could be allocated in one big buffer and returned here.
	return nullptr;
}

void* FTmvMediaFrameMipTextureBuffer::GetPlaneBufferForComponent(int32 InComponentIndex)
{
	// Use the mip info to find the plane index for this component
	const int32 PlaneIndex = MipInfo.GetPlaneIndexForComponent(InComponentIndex);
	if (PlaneBuffers.IsValidIndex(PlaneIndex) && PlaneBuffers[PlaneIndex])
	{
		return PlaneBuffers[PlaneIndex]->Buffer.GetData();
	}
	return nullptr;
}

FShaderResourceViewRHIRef FTmvMediaFrameMipTextureBuffer::GetShaderResourceView(int32 InComponentIndex) const
{
	// Use the mip info to find the plane index for this component
	const int32 PlaneIndex = MipInfo.GetPlaneIndexForComponent(InComponentIndex);
	if (PlaneTexturesRT.IsValidIndex(PlaneIndex) && PlaneTexturesRT[PlaneIndex])
	{
		return PlaneTexturesRT[PlaneIndex]->ShaderResourceView;
	}
	return nullptr;
}

void FTmvMediaFrameMipTextureBuffer::CopyTileRegions(int32 InFrameId, const FTmvMediaFrameMipInfo& InTmvMipInfo, TConstArrayView<FIntRect> InTileRegions, TConstArrayView<FTmvMediaShaderTileDesc> InTileInfos)
{
	using namespace UE::TmvConverterTextureBuffer::Private;
	
	TArray<FBufferRegion> TmpBufferRegionsToCopy = CalculateBufferRegionsToCopy(InTmvMipInfo, InTileRegions);
	TSharedPtr<FTmvMediaFrameMipBuffer> BufferData = AsShared();

	ENQUEUE_RENDER_COMMAND(CopyFromUploadBuffer)([BufferData, BufferRegionsToCopy = MoveTemp(TmpBufferRegionsToCopy), FrameId = InFrameId](FRHICommandListImmediate& InRHICmdList)
	{
		RHI_BREADCRUMB_EVENT_STAT_F(InRHICmdList, TmvConverter_UploadTextureRegions, "TmvMediaConverter.StartCopy", "TmvMediaConverter.StartCopy %d", FrameId);
		SCOPED_GPU_STAT(InRHICmdList, TmvConverter_UploadTextureRegions);

		FTmvMediaFrameMipTextureBuffer* TextureBuffer = static_cast<FTmvMediaFrameMipTextureBuffer*>(BufferData.Get());

		for (const TSharedPtr<FPlaneTextureResource>& PlaneTexture : TextureBuffer->PlaneTexturesRT)
		{
			if (PlaneTexture && PlaneTexture->Texture && PlaneTexture->CpuBuffer)
			{
				const uint32 SourcePitch = PlaneTexture->CpuBuffer->Pitch;
				const uint8* Data = PlaneTexture->CpuBuffer->Buffer.GetData();

				if (!BufferRegionsToCopy.IsEmpty())
				{
					for (const FBufferRegion& Region : BufferRegionsToCopy)
					{
						// @todo: support interleaved layouts. Need a texture update for each interleaved component.
						InRHICmdList.UpdateTexture2D(PlaneTexture->Texture, 0, CalculateTextureRegion(Region.Offset, Region.Size, PlaneTexture->Info), SourcePitch, Data);
					}
				}
				else
				{
					// Update the whole buffer
					const FUpdateTextureRegion2D Region(0, 0, 0, 0, PlaneTexture->Info.Width, PlaneTexture->Info.Height);
					// @todo: support interleaved layouts. Need a texture update for each interleaved component.
					InRHICmdList.UpdateTexture2D(PlaneTexture->Texture, 0, Region, SourcePitch, Data);
				}
			}
		}
	});
}

bool FTmvMediaFrameMipTextureBuffer::IsValid() const
{
	if (PlaneTexturesRT.IsEmpty())
	{
		return false;
	}

	for (const TSharedPtr<FPlaneTextureResource>& PlaneTexture : PlaneTexturesRT)
	{
		if (!PlaneTexture.IsValid() || !PlaneTexture->ShaderResourceView)
		{
			return false;
		}
	}

	return true;
}

