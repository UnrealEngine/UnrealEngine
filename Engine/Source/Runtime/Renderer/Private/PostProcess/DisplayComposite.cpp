// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/DisplayComposite.h"
#include "HDRHelper.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessCombineLUTs.h"
#include "PostProcess/PostProcessing.h" // IsPostProcessingWithAlphaChannelSupported
#include "SceneRendering.h"
#include "SystemTextures.h"

FDisplayEncodingParameters GetDisplayEncodingParameters(const FViewInfo& View, EDisplayColorEncoding Encoding)
{
	FDisplayEncodingParameters Parameters;
	Parameters.OutputDevice = GetTonemapperOutputDeviceParameters(*View.Family);
	Parameters.TonemappingSDRInvEOTF = GetTonemappingSDRInvEOTF(View.FinalPostProcessSettings);
	Parameters.bDisplayGammaAdjusted = DoesTonemapperApplyDisplayGammaAdjustment(View.FinalPostProcessSettings);
	Parameters.DisplayColorEncoding = static_cast<uint32>(Encoding);
	// 1.0 white on HDR output devices, matching Slate UI.
	Parameters.UILuminance = HDRGetUILuminance(View.Family->RenderTargetHDRPaperWhiteInNits, Parameters.OutputDevice.OutputMaxLuminance);
	return Parameters;
}

class FDisplayCompositePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDisplayCompositePS);
	SHADER_USE_PARAMETER_STRUCT(FDisplayCompositePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackgroundTexture)
		SHADER_PARAMETER(FIntPoint, BackgroundOffset)
		SHADER_PARAMETER(uint32, bHasBackground)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, ForegroundTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ForegroundSampler)
		SHADER_PARAMETER(FScreenTransform, SvPositionToForegroundTexel)
		SHADER_PARAMETER(FVector2f, ForegroundMin)
		SHADER_PARAMETER(FVector2f, ForegroundMax)
		SHADER_PARAMETER(FVector2f, ForegroundExtentInverse)
		SHADER_PARAMETER(uint32, bStraightAlpha)
		SHADER_PARAMETER(uint32, bOpaque)
		SHADER_PARAMETER(uint32, bSRGB)
		SHADER_PARAMETER(uint32, bMonochrome)
		SHADER_PARAMETER(uint32, bOutputDevice)
		SHADER_PARAMETER(uint32, bDisplayGamma)
		SHADER_PARAMETER(uint32, bProcessAlpha)
		SHADER_PARAMETER(float, OpaqueAlpha)
		SHADER_PARAMETER_STRUCT_INCLUDE(FDisplayEncodingParameters, DisplayEncoding)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FDisplayCompositePS, "/Engine/Private/DisplayComposite.usf", "MainPS", SF_Pixel);

void AddDisplayCompositePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& Foreground,
	const FScreenPassRenderTarget& Output,
	EDisplayColorEncoding OutputEncoding,
	EDisplayCompositeFlags Flags,
	const FIntRect& ForegroundDestRect,
	const FScreenPassTexture& Background)
{
	check(Foreground.IsValid() && Output.IsValid());
	check(!Background.IsValid() || Background.ViewRect.Size() == Output.ViewRect.Size());

	const FIntPoint OutputSize = Output.ViewRect.Size();
	const bool bOpaque = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::Opaque);

	// Bilinear filtering skips texels when minifying more than 2x: sample the smallest mip that isn't magnified.
	const FIntRect DestRect = ForegroundDestRect.Area() > 0 ? ForegroundDestRect : Output.ViewRect;
	const FVector2f Minification = FVector2f(Foreground.ViewRect.Size()) / FVector2f(DestRect.Size().ComponentMax(FIntPoint(1, 1)));
	const float LeastMinification = FMath::Min(Minification.X, Minification.Y);
	int32 MipIndex = LeastMinification > 1.0f ? FMath::Min(FMath::FloorToInt32(FMath::Log2(LeastMinification)), int32(Foreground.Texture->Desc.NumMips) - 1) : 0;
	// A mip texel straddling an edge of the view rect, e.g. of a crop, averages in texels outside it, which clamping can't remove: sample the
	// largest such mip the view rect is aligned to. The texture's edges are aligned to any mip, an odd sized level drops texels instead.
	const FIntPoint Extent = Foreground.Texture->Desc.Extent;
	const auto IsAlignedToMip = [&Foreground, Extent](int32 Mip)
	{
		const int32 Mask = (1 << Mip) - 1;
		const FIntRect& Rect = Foreground.ViewRect;
		return (Rect.Min.X & Mask) == 0 && (Rect.Min.Y & Mask) == 0
			&& ((Rect.Max.X & Mask) == 0 || Rect.Max.X >= Extent.X)
			&& ((Rect.Max.Y & Mask) == 0 || Rect.Max.Y >= Extent.Y);
	};
	while (MipIndex > 0 && !IsAlignedToMip(MipIndex))
	{
		--MipIndex;
	}
	const FIntPoint MipExtent = FIntPoint(Extent.X >> MipIndex, Extent.Y >> MipIndex).ComponentMax(FIntPoint(1, 1));
	// Mip texel i covers mip 0 texels [i, i + 1) << MipIndex, so the view rect maps to the mip by scaling, without rounding. The texels the
	// view rect touches bound the filter: an odd sized mip level drops the last texel of the level above.
	const float MipScale = 1.0f / float(1 << MipIndex);
	const FIntRect MipViewRect(FIntPoint::DivideAndRoundDown(Foreground.ViewRect.Min, 1 << MipIndex),
		FIntPoint::DivideAndRoundUp(Foreground.ViewRect.Max, 1 << MipIndex).ComponentMin(MipExtent));

	FDisplayCompositePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDisplayCompositePS::FParameters>();
	PassParameters->BackgroundTexture = Background.IsValid() ? Background.Texture : GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters->BackgroundOffset = Background.ViewRect.Min - Output.ViewRect.Min;
	PassParameters->bHasBackground = Background.IsValid();
	PassParameters->ForegroundTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Foreground.Texture, MipIndex));
	PassParameters->ForegroundSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->SvPositionToForegroundTexel = FScreenTransform::SvPositionToViewportUV(DestRect)
		* FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Foreground), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TexelPosition)
		* MipScale;
	PassParameters->ForegroundMin = FVector2f(MipViewRect.Min);
	PassParameters->ForegroundMax = FVector2f(MipViewRect.Max);
	PassParameters->ForegroundExtentInverse = FVector2f(1.0f / MipExtent.X, 1.0f / MipExtent.Y);
	PassParameters->bStraightAlpha = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::StraightAlpha);
	PassParameters->bOpaque = bOpaque;
	PassParameters->bSRGB = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::SRGB);
	PassParameters->bMonochrome = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::Monochrome);
	PassParameters->bDisplayGamma = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::DisplayGamma);
	PassParameters->bOutputDevice = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::OutputDevice);
	PassParameters->bProcessAlpha = IsPostProcessingWithAlphaChannelSupported();
	// Scene color alpha is inverted (0 is opaque), unless post processing inverted it back, see EngineShowFlags.AlphaInvert.
	PassParameters->OpaqueAlpha = View.Family->EngineShowFlags.AlphaInvert ? 1.0f : 0.0f;
	PassParameters->DisplayEncoding = GetDisplayEncodingParameters(View, OutputEncoding);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ELoad);

	TShaderMapRef<FDisplayCompositePS> PixelShader(View.ShaderMap);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("DisplayComposite %dx%d", OutputSize.X, OutputSize.Y),
		PixelShader,
		PassParameters,
		Output.ViewRect);
}
