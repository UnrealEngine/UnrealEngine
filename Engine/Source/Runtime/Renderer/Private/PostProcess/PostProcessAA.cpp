// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessAA.h"
#include "PostProcess/PostProcessing.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "PixelShaderUtils.h"
#include "SceneRendering.h"
#include "StereoRendering.h"

DECLARE_GPU_STAT(FXAA);

TAutoConsoleVariable<int32> CVarFXAAQuality(
	TEXT("r.FXAA.Quality"), 4,
	TEXT("Selects the quality permutation of FXAA.\n")
	TEXT(" 0: Console\n")
	TEXT(" 1: PC medium-dither 3-sample\n")
	TEXT(" 2: PC medium-dither 5-sample\n")
	TEXT(" 3: PC medium-dither 8-sample\n")
	TEXT(" 4: PC low-dither 12-sample (Default)\n")
	TEXT(" 5: PC extrem quality 12-samples"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarFXAAMobile(
	TEXT("r.FXAA.Mobile"), 0,
	TEXT("Mobile renderer: uses a cheaper FXAA when the tonemapper can store luma in RGBA8 alpha\n")
	TEXT(" 0: off (default)\n")
	TEXT(" 1: mobile FXAA"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

class FFXAAPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FFXAAPS);
	SHADER_USE_PARAMETER_STRUCT(FFXAAPS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	class FAlphaChannelDim : SHADER_PERMUTATION_BOOL("DIM_ALPHA_CHANNEL");
	class FQualityDimension : SHADER_PERMUTATION_ENUM_CLASS("FXAA_PRESET", EFXAAQuality);
	using FPermutationDomain = TShaderPermutationDomain<FAlphaChannelDim, FQualityDimension>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(FVector4f, fxaaConsoleRcpFrameOpt)
		SHADER_PARAMETER(FVector4f, fxaaConsoleRcpFrameOpt2)
		SHADER_PARAMETER(float, fxaaQualitySubpix)
		SHADER_PARAMETER(float, fxaaQualityEdgeThreshold)
		SHADER_PARAMETER(float, fxaaQualityEdgeThresholdMin)
		SHADER_PARAMETER(float, fxaaConsoleEdgeSharpness)
		SHADER_PARAMETER(float, fxaaConsoleEdgeThreshold)
		SHADER_PARAMETER(float, fxaaConsoleEdgeThresholdMin)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FFXAAPS, "/Engine/Private/FXAAShader.usf", "FxaaPS", SF_Pixel);

class FFXAAMobilePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FFXAAMobilePS);
	SHADER_USE_PARAMETER_STRUCT(FFXAAMobilePS, FGlobalShader);
	using FParameters = FFXAAPS::FParameters;

	class FClampMaxDim : SHADER_PERMUTATION_BOOL("FXAA_MOBILE_CLAMP_MAX");
	using FPermutationDomain = TShaderPermutationDomain<FClampMaxDim>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("FXAA_MOBILE"), 1);

		// The shader is written for fp16 math with fp32 UVs
		OutEnvironment.CompilerFlags.Remove(CFLAG_ForceFullFloatPrecision);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFXAAMobilePS, "/Engine/Private/FXAAShader.usf", "FxaaMobilePS", SF_Pixel);

EFXAAQuality GetFXAAQuality()
{
	return EFXAAQuality(FMath::Clamp(CVarFXAAQuality.GetValueOnRenderThread(), 0, 5));
}

bool IsFXAAMobileLumaInAlphaRequested()
{
	return CVarFXAAMobile.GetValueOnRenderThread() >= 1;
}

static bool CanStoreFXAALumaInAlpha(EPixelFormat Format)
{
	return Format == PF_R8G8B8A8 || Format == PF_B8G8R8A8;
}

static bool CanUseFXAAMobileShader(const FSceneView& View, const FScreenPassTexture& SceneColor, bool bLumaInAlpha)
{
	return bLumaInAlpha
		&& CanStoreFXAALumaInAlpha(SceneColor.Texture->Desc.Format)
		&& IsMobilePlatform(View.GetShaderPlatform())
		&& !View.UsesMobileMultiViewShaders()
		&& !IStereoRendering::IsStereoEyeView(View)
		&& SceneColor.ViewRect.Min == FIntPoint::ZeroValue;
}

FScreenPassTexture AddFXAAPass(FRDGBuilder& GraphBuilder, const FSceneView& InSceneView, const FFXAAInputs& Inputs)
{
	
	check(Inputs.SceneColor.IsValid());
	check(Inputs.Quality != EFXAAQuality::MAX);

	checkSlow(InSceneView.bIsViewInfo);
	const FViewInfo& View = static_cast<const FViewInfo&>(InSceneView);

	RDG_EVENT_SCOPE_STAT(GraphBuilder, FXAA, "FXAA");

	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Inputs.SceneColor, View.GetOverwriteLoadAction(), TEXT("FXAA"));
	}

	// Texel-snapped gathers require 1:1 input and output sizes
	const bool bMobileShader = CanUseFXAAMobileShader(View, Inputs.SceneColor, Inputs.bLumaInAlpha)
		&& Output.ViewRect.Size() == Inputs.SceneColor.ViewRect.Size();

	const FVector2f OutputExtentInverse = FVector2f(1.0f / (float)Output.Texture->Desc.Extent.X, 1.0f / (float)Output.Texture->Desc.Extent.Y);

	FRHISamplerState* BilinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	FFXAAPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFXAAPS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	PassParameters->Input = GetScreenPassTextureInput(Inputs.SceneColor, BilinearClampSampler);
	PassParameters->SvPositionToInputTextureUV = (
		FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Inputs.SceneColor), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV));

	{
		float N = 0.5f;
		FVector4f Value(-N * OutputExtentInverse.X, -N * OutputExtentInverse.Y, N * OutputExtentInverse.X, N * OutputExtentInverse.Y);
		PassParameters->fxaaConsoleRcpFrameOpt = Value;
	}

	{
		float N = 2.0f;
		FVector4f Value(-N * OutputExtentInverse.X, -N * OutputExtentInverse.Y, N * OutputExtentInverse.X, N * OutputExtentInverse.Y);
		PassParameters->fxaaConsoleRcpFrameOpt2 = Value;
	}

	PassParameters->fxaaQualitySubpix = 0.75f;
	PassParameters->fxaaQualityEdgeThreshold = 0.166f;
	PassParameters->fxaaQualityEdgeThresholdMin = 0.0833f;
	PassParameters->fxaaConsoleEdgeSharpness = 8.0f;
	PassParameters->fxaaConsoleEdgeThreshold = 0.125f;
	PassParameters->fxaaConsoleEdgeThresholdMin = 0.05f;

	if (bMobileShader)
	{
		const FIntPoint InputExtent = Inputs.SceneColor.Texture->Desc.Extent;

		// The mobile shader steps its taps in input texels
		const FVector2f InputExtentInverse = FVector2f(1.0f / (float)InputExtent.X, 1.0f / (float)InputExtent.Y);
		PassParameters->fxaaConsoleRcpFrameOpt = FVector4f(-0.5f * InputExtentInverse.X, -0.5f * InputExtentInverse.Y, 0.5f * InputExtentInverse.X, 0.5f * InputExtentInverse.Y);
		PassParameters->fxaaConsoleRcpFrameOpt2 = FVector4f(-2.0f * InputExtentInverse.X, -2.0f * InputExtentInverse.Y, 2.0f * InputExtentInverse.X, 2.0f * InputExtentInverse.Y);

		const FIntPoint InputSize = Inputs.SceneColor.ViewRect.Size();
		const bool bClampMax = Inputs.SceneColor.ViewRect.Max != InputExtent;

		const int32 ClampMarginInInputTexels = 6;
		FIntRect UnclampedRect = Output.ViewRect;
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			if (Inputs.SceneColor.ViewRect.Max[Axis] != InputExtent[Axis])
			{
				UnclampedRect.Max[Axis] = Output.ViewRect.Min[Axis] + FMath::Max(0, InputSize[Axis] - ClampMarginInInputTexels);
			}
		}

		FFXAAMobilePS::FPermutationDomain PixelPermutationVector;
		PixelPermutationVector.Set<FFXAAMobilePS::FClampMaxDim>(false);
		TShaderMapRef<FFXAAMobilePS> PixelShader(View.ShaderMap, PixelPermutationVector);

		PixelPermutationVector.Set<FFXAAMobilePS::FClampMaxDim>(true);
		TShaderMapRef<FFXAAMobilePS> ClampedPixelShader(View.ShaderMap, PixelPermutationVector);

		ClearUnusedGraphResources(PixelShader, ClampedPixelShader, PassParameters);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("FXAA(Mobile%s) %dx%d -> %dx%d PS",
				bClampMax ? TEXT(" ClampMax") : TEXT(""),
				Inputs.SceneColor.ViewRect.Width(),
				Inputs.SceneColor.ViewRect.Height(),
				Output.ViewRect.Width(),
				Output.ViewRect.Height()),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, ShaderMap = View.ShaderMap, PixelShader, ClampedPixelShader, ViewRect = Output.ViewRect, UnclampedRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			// One viewport keeps the UVs of a single draw; SetViewport resets the scissor on the mobile RHIs, so set each scissor after it
			RHICmdList.SetViewport((float)ViewRect.Min.X, (float)ViewRect.Min.Y, 0.0f, (float)ViewRect.Max.X, (float)ViewRect.Max.Y, 1.0f);

			const auto DrawRect = [&RHICmdList, ShaderMap, PassParameters](const TShaderRef<FFXAAMobilePS>& Shader, const FIntRect& Rect)
			{
				if (Rect.Width() > 0 && Rect.Height() > 0)
				{
					FGraphicsPipelineStateInitializer GraphicsPSOInit;
					FPixelShaderUtils::InitFullscreenPipelineState(RHICmdList, ShaderMap, Shader, GraphicsPSOInit);
					SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
					SetShaderParameters(RHICmdList, Shader, Shader.GetPixelShader(), *PassParameters);
					RHICmdList.SetScissorRect(true, Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
					FPixelShaderUtils::DrawFullscreenTriangle(RHICmdList);
				}
			};

			// Interior, then the right and bottom strips next to the max edge.
			DrawRect(PixelShader, UnclampedRect);
			DrawRect(ClampedPixelShader, FIntRect(UnclampedRect.Max.X, ViewRect.Min.Y, ViewRect.Max.X, ViewRect.Max.Y));
			DrawRect(ClampedPixelShader, FIntRect(ViewRect.Min.X, UnclampedRect.Max.Y, UnclampedRect.Max.X, ViewRect.Max.Y));
			RHICmdList.SetScissorRect(false, 0, 0, 0, 0);
		});

		return Output;
	}

	FFXAAPS::FPermutationDomain PixelPermutationVector;
	PixelPermutationVector.Set<FFXAAPS::FAlphaChannelDim>(IsPostProcessingWithAlphaChannelSupported());
	PixelPermutationVector.Set<FFXAAPS::FQualityDimension>(Inputs.Quality);

	TShaderMapRef<FFXAAPS> PixelShader(View.ShaderMap, PixelPermutationVector);

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("FXAA(Quality=%d%s) %dx%d PS",
			Inputs.Quality,
			PixelPermutationVector.Get<FFXAAPS::FAlphaChannelDim>() ? TEXT(" Alpha") : TEXT(""),
			Output.ViewRect.Width(),
			Output.ViewRect.Height()),
		PixelShader,
		PassParameters,
		Output.ViewRect);

	return MoveTemp(Output);
}
