// Copyright Epic Games, Inc. All Rights Reserved.

#include "SampleConverter/TmvMediaTextureSampleConverter.h"

#include "ColorManagement/ColorSpace.h"
#include "MediaShaders.h"
#include "PostProcess/DrawRectangle.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "ScreenPass.h"
#include "TmvMediaLog.h"
#include "TmvTextureBufferSwizzlingShader.h"
#include "TmvStructuredBufferSwizzlingShader.h"

DECLARE_GPU_STAT_NAMED(TmvMediaConverter, TEXT("TmvMediaConverter"));
DECLARE_GPU_STAT_NAMED(TmvMediaConverter_MipRender, TEXT("TmvMediaConverter.MipRender"));
DECLARE_GPU_STAT_NAMED(TmvMediaConverter_MipUpscale, TEXT("TmvMediaConverter.MipRender.MipUpscale"));

static bool bTmvConverterTintMipmaps = false;
static FAutoConsoleVariableRef CVarTmvConverterTintMipmaps(
	TEXT("TmvConverter.TintMipmaps"),
	bTmvConverterTintMipmaps,
	TEXT("The TMV sample converter will tint the mipmaps for visualizing (0-Red, 1-Green, 2-blue, 3-Yellow, 4+Pink).\n"),
	ECVF_RenderThreadSafe);

namespace UE::TmvMediaConverter::Private
{
	/** This function is similar to DrawScreenPass in OpenColorIODisplayExtension.cpp except it is catered for Viewless texture rendering. */
	template<typename TSetupFunction>
	void DrawScreenPass(
		FRHICommandListImmediate& RHICmdList,
		const FIntPoint& OutputResolution,
		const FIntRect& Viewport,
		const FScreenPassPipelineState& PipelineState,
		TSetupFunction SetupFunction)
	{
		RHICmdList.SetViewport(Viewport.Min.X, Viewport.Min.Y, 0.f, Viewport.Max.X, Viewport.Max.Y, 1.0f);

		SetScreenPassPipelineState(RHICmdList, PipelineState);

		// Setting up buffers.
		SetupFunction(RHICmdList);

		EDrawRectangleFlags DrawRectangleFlags = EDRF_UseTriangleOptimization;

		UE::Renderer::PostProcess::DrawPostProcessPass(
			RHICmdList,
			PipelineState.VertexShader,
			0, 0, OutputResolution.X, OutputResolution.Y,
			Viewport.Min.X, Viewport.Min.Y, Viewport.Width(), Viewport.Height(),
			OutputResolution,
			OutputResolution,
			INDEX_NONE,
			false,
			DrawRectangleFlags);
	}

	uint32 GetMaxValue(uint8 InBitDepth)
	{
		return (1u << static_cast<uint32>(InBitDepth)) - 1;
	}

	/** Normalization factor for _UINT (not normalized) buffer lookup. */
	float GetDataNorm(ETmvMediaFrameComponentType InType, uint8 InBitDepth)
	{
		if (InType == ETmvMediaFrameComponentType::Int)
		{
			return 1.0f/static_cast<float>(GetMaxValue(InBitDepth));
		}
		return 1.0f;
	}

	/**
	 * Scale factor for normalized _UNORM texture lookup.
	 * This is scaling the data from a representation in InBitDepth bits to a number of bits aligned to bytes.
	 */
	float GetDataScale(ETmvMediaFrameComponentType InType, uint8 InBitDepth)
	{
		if (InType == ETmvMediaFrameComponentType::Int && InBitDepth > 0)
		{
			// 10 bits max value should scale to 16 bits max value e.g. 1023 should scale to 65535. The scale would be 65535/1023.
			return static_cast<float>(GetMaxValue((InBitDepth + 7) & ~7))/static_cast<float>(GetMaxValue(InBitDepth));
		}
		return 1.0f;
	}

	// @todo: move to MediaShaders.
	const FVector YUVOffset12bits = FVector(256.0f/4095.0f, 2048.0f/4095.0f, 2048.0f/4095.0f);
	
	FVector GetYUVOffset(ETmvMediaFrameComponentType InType, uint8 InBitDepth)
	{
		if (InType == ETmvMediaFrameComponentType::Int)
		{
			switch (InBitDepth)
			{
			case 8:
				return MediaShaders::YUVOffset8bits;
			case 10:
				return MediaShaders::YUVOffset10bits;
			case 12:
				return YUVOffset12bits;
			case 16:
				return MediaShaders::YUVOffset16bits;
			default:
				return MediaShaders::YUVOffset16bits;
			}
		}

		return MediaShaders::YUVOffsetFloat;
	}

	FMatrix CombineColorTransformAndOffset(const FMatrix& InMatrix, const FVector& InYUVOffset, float InDataNorm)
	{
			FMatrix Pre = FMatrix::Identity;
			Pre.M[0][0] = InDataNorm;
			Pre.M[1][1] = InDataNorm;
			Pre.M[2][2] = InDataNorm;
			Pre.M[0][3] = -InYUVOffset.X;
			Pre.M[1][3] = -InYUVOffset.Y;
			Pre.M[2][3] = -InYUVOffset.Z;
			return InMatrix * Pre;
	}

	// Calculating the tile buffer stride, with some extra validation.
	// @remark this value is only used by the shader in tiled mode.
	int32 GetTileBufferFullStride(const FTmvMediaFrameMipInfo& InMipInfo)
	{
		// Note: this should already be caught in the buffer allocation. This is just extra safety.
		
		// In tiled mode, the plane info is per tile.
		// The shader is limited to an int32 for this value.
		// It should be reasonable to expect the tile buffer stride to be small enough to fit in under 2 GB.
		const SIZE_T AllPlaneStride = InMipInfo.GetAllPlaneMemorySizeInBytes();
		if (ensureMsgf(AllPlaneStride <= MAX_int32, TEXT("The tile buffer stride exceed 2 GB. This is not supported by the conversion shader.")))
		{
			return static_cast<int32>(AllPlaneStride);
		}
		return 0;
	}

	static constexpr int NumMipColors = 5;
	static FLinearColor MipmapColorizing[5] =
		{
		{1.0f, 0.0f, 0.0f, 0.5f}, // red
		{0.0f, 1.0f, 0.0f, 0.5f}, // green
		{0.0f, 0.0f, 1.0f, 0.5f}, // blue
		{1.0f, 1.0f, 0.0f, 0.5f}, // yellow
		{1.0f, 0.0f, 1.0f, 0.5f}  // purple
		};

	void RenderMip_PlaneTextures
		( FRHICommandListImmediate& RHICmdList
		, const FTextureRHIRef& RenderTargetTextureRHI
		, const FTmvMediaTextureSampleConverterParameters& ConverterParams
		, int32 SampleMipLevel
		, int32 TextureMipLevel
		, const FTmvMediaFrameMipBufferHandle& BufferData
		, const FIntPoint& SampleSize
		, const FIntPoint& TextureSize
		, const TArray<FIntRect>& MipViewports)
	{
		RHI_BREADCRUMB_EVENT_STAT(RHICmdList, TmvMediaConverter_MipRender, "TmvMediaConverter.MipRender");
		SCOPED_GPU_STAT(RHICmdList, TmvMediaConverter_MipRender);

		FRHIRenderPassInfo RPInfo(RenderTargetTextureRHI, ERenderTargetActions::DontLoad_Store, nullptr, TextureMipLevel);
		RHICmdList.BeginRenderPass(RPInfo, TEXT("TmvTextureSwizzle"));

		const FTmvMediaFrameMipInfo& MipInfo = BufferData->GetMipInfoRef();
		
		FTmvTextureBufferSwizzlePS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FTmvTextureBufferSwizzlePS::FNumComponents>(MipInfo.NumComponents - 1);

		FTmvTextureBufferSwizzlePS::FParameters Parameters = FTmvTextureBufferSwizzlePS::FParameters();

		Parameters.AlphaScale = MipInfo.Planes.Num() == 4 ? GetDataScale(MipInfo.Planes[3].Type, MipInfo.Planes[3].BitDepth) : 1.0f;

		Parameters.bConvertYUV = MipInfo.ColorModel == ETmvMediaFrameColorModel::YUV ? 1u : 0u;
		if (Parameters.bConvertYUV)
		{
			const FVector YUVOffset = GetYUVOffset(MipInfo.Planes[0].Type, MipInfo.Planes[0].BitDepth); 
			const float DataScale = GetDataScale(MipInfo.Planes[0].Type, MipInfo.Planes[0].BitDepth);
			Parameters.YUVMatrix = static_cast<FMatrix44f>(CombineColorTransformAndOffset(MediaShaders::YuvToRgbRec709Scaled, YUVOffset, DataScale));
		}
		else
		{
			Parameters.YUVMatrix = FMatrix44f::Identity;
		}

		if (ConverterParams.SourceColorSettings.IsValid())
		{
			Parameters.bApplyColorTransform = 1u;
			Parameters.EOTF = static_cast<uint32>(ConverterParams.SourceColorSettings->GetEncodingOverride());

			const UE::Color::FColorSpace& DestinationCS = UE::Color::FColorSpace::GetWorking();
			const UE::Color::FColorSpace& SourceCS = ConverterParams.SourceColorSettings->GetColorSpaceOverride(DestinationCS);
			
			if (SourceCS.Equals(DestinationCS))
			{
				Parameters.ColorSpaceMatrix = FMatrix44f::Identity;
			}
			else
			{
				const UE::Color::EChromaticAdaptationMethod Method = ConverterParams.SourceColorSettings->GetChromaticAdaptationMethod();
				Parameters.ColorSpaceMatrix = UE::Color::Transpose<float>(UE::Color::FColorSpaceTransform(SourceCS, DestinationCS, Method));
			}
		}
		else
		{
			Parameters.bApplyColorTransform = 0u;
			Parameters.EOTF = 0u;
			Parameters.ColorSpaceMatrix = FMatrix44f::Identity;
		}

		if (bTmvConverterTintMipmaps)
		{
			int TintIdx = FMath::Min(NumMipColors-1, TextureMipLevel);
			Parameters.MipTint = MipmapColorizing[TintIdx];
		}
		else
		{
			Parameters.MipTint = FLinearColor(1.0f, 1.0f, 1.0f, 0.0f);
		}
		
		Parameters.InPlaneTexture0 = BufferData->GetShaderResourceView(0);
		Parameters.InPlaneTexture1 = BufferData->GetShaderResourceView(1);
		Parameters.InPlaneTexture2 = BufferData->GetShaderResourceView(2);
		Parameters.InPlaneTexture3 = BufferData->GetShaderResourceView(3);

		Parameters.InPlaneTextureSampler = TStaticSamplerState<SF_Point>::GetRHI();

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);

		TShaderMapRef<FTmvSwizzleVS> SwizzleShaderVS(ShaderMap);
		TShaderMapRef<FTmvTextureBufferSwizzlePS> SwizzleShaderPS(ShaderMap, PermutationVector);

		FScreenPassPipelineState PipelineState(SwizzleShaderVS, SwizzleShaderPS, TStaticBlendState<>::GetRHI(), TStaticDepthStencilState<false, CF_Always>::GetRHI());

		// If there are tiles determines if we should deliver tiles one by one or in a bulk.
		for (const FIntRect& Viewport : MipViewports)
		{
			DrawScreenPass(RHICmdList, TextureSize, Viewport, PipelineState, [&](FRHICommandListImmediate& InRHICmdList)
				{
					SetShaderParameters(InRHICmdList, SwizzleShaderPS, SwizzleShaderPS.GetPixelShader(), Parameters);
				});
		}

		// Resolve render target.
		RHICmdList.EndRenderPass();
	}
	
	void RenderMip_StructuredBuffer
		( FRHICommandListImmediate& RHICmdList
		, const FTextureRHIRef& RenderTargetTextureRHI
		, const FTmvMediaTextureSampleConverterParameters& ConverterParams
		, int32 SampleMipLevel
		, int32 TextureMipLevel
		, const FTmvMediaFrameMipBufferHandle& BufferData
		, const FIntPoint& SampleSize
		, const FIntPoint& TextureSize
		, const TArray<FIntRect>& MipViewports)
	{
		RHI_BREADCRUMB_EVENT_STAT(RHICmdList, TmvMediaConverter_MipRender, "TmvMediaConverter.MipRender");
		SCOPED_GPU_STAT(RHICmdList, TmvMediaConverter_MipRender);

		FRHIRenderPassInfo RPInfo(RenderTargetTextureRHI, ERenderTargetActions::DontLoad_Store, nullptr, TextureMipLevel);
		RHICmdList.BeginRenderPass(RPInfo, TEXT("TmvTextureSwizzle"));

		const FTmvMediaFrameMipInfo& MipInfo = BufferData->GetMipInfoRef();
		
		FTmvStructuredBufferSwizzlePS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FTmvStructuredBufferSwizzlePS::FNumComponents>(MipInfo.NumComponents - 1);
		PermutationVector.Set<FTmvStructuredBufferSwizzlePS::FElementFormat>(MipInfo.Planes[0].Type == ETmvMediaFrameComponentType::Float ? 0 : 1);

		// Can have tiles but be planar. Need another parameter for planar vs tiled layout.
		ETmvSwizzleBufferLayouts BufferLayout = ETmvSwizzleBufferLayouts::PlanarFull;
		switch (MipInfo.Layout)
		{
		case ETmvMediaFrameBufferLayout::Tiled:
			// Check if we have tile info for this mip level.
			if (ConverterParams.TileInfoPerMipLevel.Num() > SampleMipLevel && ConverterParams.TileInfoPerMipLevel[SampleMipLevel].Num() > 0)
			{
				// Tiles are resolved through lookup of tile info.
				BufferLayout = ETmvSwizzleBufferLayouts::TiledPartial;
			}
			else
			{
				// If no tile info, we assume it is a standard full tiled layout.
				BufferLayout = ETmvSwizzleBufferLayouts::TiledFull;
			}
			 break;
		case ETmvMediaFrameBufferLayout::ScanLine:
			BufferLayout = ETmvSwizzleBufferLayouts::PlanarFull;
			break;
		}
		PermutationVector.Set<FTmvStructuredBufferSwizzlePS::FBufferLayout>(static_cast<int32>(BufferLayout)); 

		FTmvStructuredBufferSwizzlePS::FParameters Parameters = FTmvStructuredBufferSwizzlePS::FParameters();
		Parameters.DestTextureSize = SampleSize;
		Parameters.TileSize = ConverterParams.TileDimWithBorders;
		Parameters.TileBufferFullStride =  MipInfo.Layout == ETmvMediaFrameBufferLayout::Tiled ? GetTileBufferFullStride(MipInfo) : 0;

		// Setup memory layout of the planes
		for (int32 ComponentIndex = 0; ComponentIndex < MipInfo.NumComponents; ComponentIndex++)
		{
			int32 ComponentIndexInPlane = 0;
			int32 PlaneIndex = MipInfo.GetPlaneIndexForComponent(ComponentIndex, &ComponentIndexInPlane);
			if (MipInfo.Planes.IsValidIndex(PlaneIndex))
			{
				const FTmvMediaFramePlaneInfo& PlaneInfo = MipInfo.Planes[PlaneIndex];

				// Calculating the offset of the component from the start of the mip buffer.
				SIZE_T ComponentOffsetInBytes = 0;
				MipInfo.GetPlaneBufferOffset(PlaneIndex, ComponentOffsetInBytes);

				if (PlaneInfo.ComponentLayout == ETmvMediaFrameComponentLayout::Interleaved)
				{
					// For interleaved components, add the interleaving offset.
					ComponentOffsetInBytes += ComponentIndexInPlane * (PlaneInfo.Stride / PlaneInfo.NumComponents);
				}
				else
				{
					// For packed components, add the offset of the component.
					ComponentOffsetInBytes += ComponentIndexInPlane * PlaneInfo.GetBytesPerComponent();
				}
				
				// Note: Shader expects strides and offsets in shorts.
				Parameters.TileBufferOffsets[ComponentIndex] = ComponentOffsetInBytes / 2;	// tiled mode, plane info is per tile.
				Parameters.TileBufferStrides[ComponentIndex] = PlaneInfo.Stride / 2;	// tiled mode, plane info is per tile.
				Parameters.PlaneBufferOffsets[ComponentIndex] = ComponentOffsetInBytes / 2;
				Parameters.PlaneBufferStrides[ComponentIndex] = PlaneInfo.Stride / 2;
				Parameters.PlaneWidthRatios[ComponentIndex] = PlaneInfo.WidthRatio;
				Parameters.PlaneHeightRatios[ComponentIndex] = PlaneInfo.HeightRatio;
			}
		}

		Parameters.AlphaScale = MipInfo.Planes.Num() == 4 ? GetDataNorm(MipInfo.Planes[3].Type, MipInfo.Planes[3].BitDepth) : 1.0f;

		Parameters.bConvertYUV = MipInfo.ColorModel == ETmvMediaFrameColorModel::YUV ? 1u : 0u;
		if (Parameters.bConvertYUV)
		{
			const FVector YUVOffset = GetYUVOffset(MipInfo.Planes[0].Type, MipInfo.Planes[0].BitDepth); 
			const float DataNorm = GetDataNorm(MipInfo.Planes[0].Type, MipInfo.Planes[0].BitDepth);
			Parameters.YUVMatrix = static_cast<FMatrix44f>(CombineColorTransformAndOffset(MediaShaders::YuvToRgbRec709Scaled, YUVOffset, DataNorm));
		}
		else
		{
			Parameters.YUVMatrix = FMatrix44f::Identity;
		}
		
		if (ConverterParams.bHasTiles)
		{
			Parameters.NumTiles = FIntPoint(FMath::CeilToInt(float(SampleSize.X) / ConverterParams.TileDimWithBorders.X), FMath::CeilToInt(float(SampleSize.Y) / ConverterParams.TileDimWithBorders.Y));
		}
		if (ConverterParams.SourceColorSettings)
		{
			Parameters.bApplyColorTransform = 1u;
			Parameters.EOTF = static_cast<uint32>(ConverterParams.SourceColorSettings->GetEncodingOverride());

			const UE::Color::FColorSpace& DestinationCS = UE::Color::FColorSpace::GetWorking();
			const UE::Color::FColorSpace& SourceCS = ConverterParams.SourceColorSettings->GetColorSpaceOverride(DestinationCS);
			
			if (SourceCS.Equals(DestinationCS))
			{
				Parameters.ColorSpaceMatrix = FMatrix44f::Identity;
			}
			else
			{
				const UE::Color::EChromaticAdaptationMethod Method = ConverterParams.SourceColorSettings->GetChromaticAdaptationMethod();
				Parameters.ColorSpaceMatrix = UE::Color::Transpose<float>(UE::Color::FColorSpaceTransform(SourceCS, DestinationCS, Method));
			}
		}
		else
		{
			Parameters.bApplyColorTransform = 0u;
			Parameters.EOTF = 0u;
			Parameters.ColorSpaceMatrix = FMatrix44f::Identity;
		}

		if (bTmvConverterTintMipmaps)
		{
			int TintIdx = FMath::Min(NumMipColors-1, TextureMipLevel);
			Parameters.MipTint = MipmapColorizing[TintIdx];
		}
		else
		{
			Parameters.MipTint = FLinearColor(1.0f, 1.0f, 1.0f, 0.0f);
		}
		
		if (ConverterParams.bHasTiles &&
			(ConverterParams.TileInfoPerMipLevel.Num() > SampleMipLevel && ConverterParams.TileInfoPerMipLevel[SampleMipLevel].Num() > 0))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_STR("TmvMediaConverter.TileDesc");

			// This buffer is allocated on already allocated block, therefore the risk of fragmentation is mitigated.
			const FRHIBufferCreateDesc CreateDesc =
				FRHIBufferCreateDesc::CreateStructured<FTmvMediaShaderTileDesc>(TEXT("TmvMediaConverter_TileDesc"), ConverterParams.TileInfoPerMipLevel[SampleMipLevel].Num())
				.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Dynamic | EBufferUsageFlags::FastVRAM)
				.SetInitActionInitializer()
				.DetermineInitialState();

			TRHIBufferInitializer<FTmvMediaShaderTileDesc> Initializer = RHICmdList.CreateBufferInitializer(CreateDesc);
			Initializer.WriteArray(MakeConstArrayView(ConverterParams.TileInfoPerMipLevel[SampleMipLevel]));

			FBufferRHIRef BufferRef = Initializer.Finalize();

			Parameters.TileMappingBuffer = RHICmdList.CreateShaderResourceView(BufferRef, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(BufferRef));
		}

		Parameters.UnswizzledBuffer = BufferData->GetShaderResourceView(0);

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);

		TShaderMapRef<FTmvSwizzleVS> SwizzleShaderVS(ShaderMap);
		TShaderMapRef<FTmvStructuredBufferSwizzlePS> SwizzleShaderPS(ShaderMap, PermutationVector);

		FScreenPassPipelineState PipelineState(SwizzleShaderVS, SwizzleShaderPS, TStaticBlendState<>::GetRHI(), TStaticDepthStencilState<false, CF_Always>::GetRHI());

		// If there are tiles determines if we should deliver tiles one by one or in a bulk.
		for (const FIntRect& Viewport : MipViewports)
		{
			DrawScreenPass(RHICmdList, TextureSize, Viewport, PipelineState, [&](FRHICommandListImmediate& InRHICmdList)
				{
					SetShaderParameters(InRHICmdList, SwizzleShaderPS, SwizzleShaderPS.GetPixelShader(), Parameters);
				});
		}

		// Resolve render target.
		RHICmdList.EndRenderPass();
	}

	void RenderMip
		( FRHICommandListImmediate& RHICmdList
		, const FTextureRHIRef& RenderTargetTextureRHI
		, const FTmvMediaTextureSampleConverterParameters& ConverterParams
		, int32 SampleMipLevel
		, int32 TextureMipLevel
		, const FTmvMediaFrameMipBufferHandle& BufferData
		, const FIntPoint& SampleSize
		, const FIntPoint& TextureSize
		, const TArray<FIntRect>& MipViewports)
	{
		if (!RenderTargetTextureRHI.IsValid() || !BufferData.IsValid())
		{
			return;
		}

		// Using the same transition pattern as ConvertTextureToOutput.
		RHICmdList.Transition(FRHITransitionInfo(RenderTargetTextureRHI, ERHIAccess::Unknown, ERHIAccess::RTV));
		
		// TMP: select the shader to use depending on having a unified mapped buffer or not. Need a better api for that.
		if (BufferData->GetMappedBuffer())
		{
			RenderMip_StructuredBuffer(RHICmdList, RenderTargetTextureRHI, ConverterParams, SampleMipLevel, TextureMipLevel, BufferData, SampleSize, TextureSize, MipViewports);
		}
		else
		{
			RenderMip_PlaneTextures(RHICmdList, RenderTargetTextureRHI, ConverterParams, SampleMipLevel, TextureMipLevel, BufferData, SampleSize, TextureSize, MipViewports);
		}

		RHICmdList.Transition(FRHITransitionInfo(RenderTargetTextureRHI, ERHIAccess::RTV, ERHIAccess::SRVGraphics));
	}


	bool RenderThreadSwizzler(FRHICommandListImmediate& RHICmdList, FTextureRHIRef RenderTargetTextureRHI, TMap<int32, FTmvMediaFrameMipBufferHandle>& MipBuffers, const FTmvMediaTextureSampleConverterParameters ConverterParams)
	{
		RHI_BREADCRUMB_EVENT_STAT_F(RHICmdList, TmvMediaConverter, "TmvMediaConverter.Convert", "TmvMediaConverter.Convert %d", ConverterParams.FrameId);
		SCOPED_GPU_STAT(RHICmdList, TmvMediaConverter);

		int32 MipToUpscale = ConverterParams.UpscaleMip;

		// Upscale to all mips below the mip to upscale.
		if (MipBuffers.Contains(MipToUpscale))
		{
			for (int32 MipLevel = 0; MipLevel <= MipToUpscale; MipLevel++)
			{
				FTmvMediaFrameMipBufferHandle BufferDataToUpscale = MipBuffers[MipToUpscale];
				if (BufferDataToUpscale.IsValid())
				{
					RHI_BREADCRUMB_EVENT_STAT(RHICmdList, TmvMediaConverter_MipUpscale, "TmvMediaConverter.MipRender.MipUpscale");
					SCOPED_GPU_STAT(RHICmdList, TmvMediaConverter_MipUpscale);
					TArray<FIntRect> FakeViewport;
					const int MipLevelDiv = 1 << MipLevel;
					const FIntPoint Dim = ConverterParams.FullResolution / MipLevelDiv;
					FakeViewport.Add(FIntRect(FIntPoint(0, 0), Dim));
					RenderMip(RHICmdList, RenderTargetTextureRHI, ConverterParams, MipToUpscale, MipLevel, BufferDataToUpscale, (ConverterParams.FullResolution / (1 << MipToUpscale)), Dim, FakeViewport);
				}
			}
		}
		else if (MipToUpscale != INDEX_NONE)
		{
			UE_LOG(LogTmvMedia, Warning, TEXT("Requested mip could not be found %d"), MipToUpscale);
		}

		for (const TPair<int32, TArray<FIntRect>>& MipLevelViewports : ConverterParams.Viewports)
		{
			int32 MipLevel = MipLevelViewports.Key;
			
			// Sanity check.
			if (!MipBuffers.Contains(MipLevel))
			{
				continue;
			}

			FTmvMediaFrameMipBufferHandle BufferData = MipBuffers[MipLevel];
			int MipLevelDiv = 1 << MipLevel;
			FIntPoint Dim = ConverterParams.FullResolution / MipLevelDiv;

			if (BufferData.IsValid() && BufferData->IsValid())
			{
				// Skip the mip to upscale because it is read and rendered already.
				if (MipLevelViewports.Key == MipToUpscale)
				{
					continue;
				}
				RenderMip(RHICmdList, RenderTargetTextureRHI, ConverterParams, MipLevel, MipLevel, BufferData, Dim, Dim, MipLevelViewports.Value);
			}
		}

		// Doesn't need further conversion so returning false.
		return false;
	}
}

FTmvMediaTextureSampleConverter::~FTmvMediaTextureSampleConverter() = default;

bool FTmvMediaTextureSampleConverter::Convert(FRHICommandListImmediate& RHICmdList, FTextureRHIRef& InDstTexture, const FConversionHints& Hints)
{
	//smell: lock MipBufferCriticalSection to protect MipBuffers or make a copy?
	return UE::TmvMediaConverter::Private::RenderThreadSwizzler(RHICmdList, InDstTexture, MipBuffers, GetParams_ThreadSafe());
}

bool FTmvMediaTextureSampleConverter::HasMipLevelBuffer(int32 RequestedMipLevel) const
{
	FScopeLock Lock(&MipBufferCriticalSection);
	return MipBuffers.Contains(RequestedMipLevel);
}

FTmvMediaFrameMipBufferHandle FTmvMediaTextureSampleConverter::GetOrCreateMipLevelBuffer(int32 RequestedMipLevel, TFunction<FTmvMediaFrameMipBufferHandle()> AllocatorFunc)
{
	FTmvMediaFrameMipBufferHandle Result;

	{
		FScopeLock Lock(&MipBufferCriticalSection);

		if (FTmvMediaFrameMipBufferHandle* BufferDataPtr = MipBuffers.Find(RequestedMipLevel))
		{
			Result = *BufferDataPtr;
		}
		else
		{
			Result = MipBuffers.Add(RequestedMipLevel, AllocatorFunc());
		}
	}
		
	// Wait for render thread buffer allocations before using resources
	Result->WaitAllocation();

	return Result;
}