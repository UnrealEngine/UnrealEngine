// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/DisplayComposite.h"
#include "CommonRenderResources.h"
#include "HDRHelper.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessCombineLUTs.h"
#include "PostProcess/PostProcessing.h" // IsPostProcessingWithAlphaChannelSupported
#include "SceneRendering.h"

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
		SHADER_PARAMETER(FIntPoint, OutputMin)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ForegroundTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ForegroundSampler)
		SHADER_PARAMETER(FScreenTransform, SvPositionToForegroundTexel)
		SHADER_PARAMETER(FVector2f, ForegroundMin)
		SHADER_PARAMETER(FVector2f, ForegroundMax)
		SHADER_PARAMETER(FVector2f, ForegroundExtentInverse)
		SHADER_PARAMETER(uint32, bStraightAlpha)
		SHADER_PARAMETER(uint32, bOpaque)
		SHADER_PARAMETER(uint32, bSRGB)
		SHADER_PARAMETER(uint32, bMonochrome)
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
	const FIntRect& ForegroundDestRect)
{
	check(Foreground.IsValid() && Output.IsValid());

	// Output is read and written: blend from a copy of the pixels the pass covers.
	const FIntPoint OutputSize = Output.ViewRect.Size();
	FRDGTextureDesc BackgroundDesc = FRDGTextureDesc::Create2D(OutputSize, Output.Texture->Desc.Format, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable);
	BackgroundDesc.Flags |= Output.Texture->Desc.Flags & TexCreate_SRGB;
	FRDGTextureRef Background = GraphBuilder.CreateTexture(BackgroundDesc, TEXT("DisplayComposite.Background"));

	// The output may be a swapchain image, which can't be copied from on Vulkan (no transfer source usage) and can't be
	// sampled on D3D12 (no shader resource usage): draw the pixels out when the output can be sampled, copy them otherwise.
	if (EnumHasAnyFlags(Output.Texture->Desc.Flags, TexCreate_ShaderResource))
	{
		FCopyRectPS::FParameters* CopyParameters = GraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
		CopyParameters->InputTexture = Output.Texture;
		CopyParameters->InputSampler = TStaticSamplerState<SF_Point>::GetRHI();
		CopyParameters->RenderTargets[0] = FRenderTargetBinding(Background, ERenderTargetLoadAction::ENoAction);

		TShaderMapRef<FCopyRectPS> CopyPixelShader(View.ShaderMap);
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DisplayComposite.Background"), View, FScreenPassTextureViewport(Background), FScreenPassTextureViewport(Output), CopyPixelShader, CopyParameters);
	}
	else
	{
		AddCopyTexturePass(GraphBuilder, Output.Texture, Background, Output.ViewRect.Min, FIntPoint::ZeroValue, OutputSize);
	}

	const FScreenPassTextureViewport ForegroundViewport(Foreground);

	FDisplayCompositePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDisplayCompositePS::FParameters>();
	PassParameters->BackgroundTexture = Background;
	PassParameters->OutputMin = Output.ViewRect.Min;
	PassParameters->ForegroundTexture = Foreground.Texture;
	PassParameters->ForegroundSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->SvPositionToForegroundTexel = FScreenTransform::SvPositionToViewportUV(ForegroundDestRect.Area() > 0 ? ForegroundDestRect : Output.ViewRect)
		* FScreenTransform::ChangeTextureBasisFromTo(ForegroundViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TexelPosition);
	PassParameters->ForegroundMin = FVector2f(Foreground.ViewRect.Min);
	PassParameters->ForegroundMax = FVector2f(Foreground.ViewRect.Max);
	PassParameters->ForegroundExtentInverse = FVector2f(1.0f / Foreground.Texture->Desc.Extent.X, 1.0f / Foreground.Texture->Desc.Extent.Y);
	PassParameters->bStraightAlpha = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::StraightAlpha);
	PassParameters->bOpaque = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::Opaque);
	PassParameters->bSRGB = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::SRGB);
	PassParameters->bMonochrome = EnumHasAnyFlags(Flags, EDisplayCompositeFlags::Monochrome);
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
