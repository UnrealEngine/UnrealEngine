// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	PostProcessLocalExposure.cpp: Post processing local exposure implementation.
=============================================================================*/

#include "PostProcess/PostProcessLocalExposure.h"
#include "PostProcess/PostProcessEyeAdaptation.h"
#include "PostProcess/PostProcessWeightedSampleSum.h"
#include "PostProcess/PostProcessDownsample.h"
#include "Curves/CurveFloat.h"
#include "SceneRendering.h"
#include "ShaderCompilerCore.h"
#include "DataDrivenShaderPlatformInfo.h"

static TAutoConsoleVariable<bool> CVarExposureBilateralGridLogLuminanceInBloomAlpha(
	TEXT("r.LocalExposure.BilateralGrid.LogLuminanceInBloomAlpha"),
	false,
	TEXT("Whether to duplicate blurred log luminance in bloom texture alpha to reduce the number of texture samples during tonemapping.\n")
	TEXT("Only gaussian bloom in the deferred renderer supports this option currently."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarExposureBilateralGridInputMipBias(
	TEXT("r.LocalExposure.BilateralGrid.InputMipBias"),
	0,
	TEXT("Whether to bias the input resolution for building the bilateral grid. Max bias is one mip. Only supported in the deferred shading path currently."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarExposureFusionTargetLuminance(
	TEXT("r.LocalExposure.ExposureFusion.TargetLuminance"),
	0.5f,
	TEXT("Target Luminance used to determine the weight of each exposure."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarExposureFusionNumLevels(
	TEXT("r.LocalExposure.ExposureFusion.NumLevels"),
	16,
	TEXT("Number of levels in the Laplacian pyramid used to blend the different exposures."),
	ECVF_RenderThreadSafe);

bool AllowLocalExposureLogLuminanceInBloomAlpha()
{
	return CVarExposureBilateralGridLogLuminanceInBloomAlpha.GetValueOnRenderThread();
}

int32 GetLocalExposureInputMipBias(const FViewInfo& View)
{
	if (GetFeatureLevelShadingPath(View.GetFeatureLevel()) != EShadingPath::Deferred)
	{
		return 0;
	}

	switch (View.FinalPostProcessSettings.LocalExposureMethod)
	{
	case ELocalExposureMethod::Bilateral:
		return FMath::Clamp(CVarExposureBilateralGridInputMipBias.GetValueOnRenderThread(), 0, 1);
	case ELocalExposureMethod::Fusion:
	default:
		return 0;
	}
}

namespace
{

class FBuildLocalExposureBilateralGridCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FBuildLocalExposureBilateralGridCS);
	SHADER_USE_PARAMETER_STRUCT(FBuildLocalExposureBilateralGridCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_STRUCT(FEyeAdaptationParameters, EyeAdaptation)
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, BilateralGridRWTexture)
	END_SHADER_PARAMETER_STRUCT()

	class FHistogramTileSize : SHADER_PERMUTATION_SPARSE_INT("HISTOGRAM_TILE_SIZE", 32, 64);
	using FPermutationDomain = TShaderPermutationDomain<FHistogramTileSize>;

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (RemapPermutation(PermutationVector) != PermutationVector)
		{
			return false;
		}

		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		const FIntPoint ThreadGroupSize = GetThreadGroupSize();
		const FIntPoint LoopSize = GetTexelsPerThread(PermutationVector);
		const uint32 HistogramSize = GetHistogramSize();

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), ThreadGroupSize.X);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), ThreadGroupSize.Y);
		OutEnvironment.SetDefine(TEXT("LOOP_SIZEX"), LoopSize.X);
		OutEnvironment.SetDefine(TEXT("LOOP_SIZEY"), LoopSize.Y);
		OutEnvironment.SetDefine(TEXT("HISTOGRAM_SIZE"), HistogramSize);
		OutEnvironment.SetDefine(TEXT("BILATERAL_GRID"), 1);

		OutEnvironment.CompilerFlags.Add(CFLAG_StandardOptimization);
	}

	static uint32 GetHistogramSize()
	{
		return 32;
	}

	static FIntPoint GetThreadGroupSize()
	{
		return FIntPoint(8, 8);
	}

	static int32 GetTileSize(int32 InputMipBias)
	{
		return InputMipBias == 1 ? 32 : 64;
	}

	static FIntPoint GetTexelsPerThread(const FPermutationDomain& PermutationVector)
	{
		const int32 TileSize = PermutationVector.Get<FHistogramTileSize>();
		const FIntPoint GroupSize = GetThreadGroupSize();
		check(TileSize % GroupSize.X == 0 && TileSize % GroupSize.Y == 0);
		return FIntPoint(TileSize) / GroupSize;
	}

	static FIntPoint GetThreadGroupCount(const FIntPoint& InputViewSize, int32 InputMipBias)
	{
		const int32 TileSize = GetTileSize(InputMipBias);
		return FIntPoint::DivideAndRoundUp(InputViewSize, TileSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FBuildLocalExposureBilateralGridCS, "/Engine/Private/PostProcessHistogram.usf", "MainCS", SF_Compute);

class FSetupLogLuminanceCS : public FGlobalShader
{
public:
	// Changing these numbers requires LocalExposure.usf to be recompiled
	static const uint32 ThreadGroupSizeX = 8;
	static const uint32 ThreadGroupSizeY = 8;

	DECLARE_GLOBAL_SHADER(FSetupLogLuminanceCS);
	SHADER_USE_PARAMETER_STRUCT(FSetupLogLuminanceCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FEyeAdaptationParameters, EyeAdaptation)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputFloat)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), ThreadGroupSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), ThreadGroupSizeY);
	}
};

IMPLEMENT_GLOBAL_SHADER(FSetupLogLuminanceCS, "/Engine/Private/PostProcessLocalExposure.usf", "SetupLogLuminanceCS", SF_Compute);

class FApplyLocalExposureCS : public FGlobalShader
{
public:
	// Changing these numbers requires LocalExposure.usf to be recompiled
	static const uint32 ThreadGroupSizeX = 8;
	static const uint32 ThreadGroupSizeY = 8;

	DECLARE_GLOBAL_SHADER(FApplyLocalExposureCS);
	SHADER_USE_PARAMETER_STRUCT(FApplyLocalExposureCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputFloat4)

		SHADER_PARAMETER_STRUCT(FEyeAdaptationParameters, EyeAdaptation)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)

		SHADER_PARAMETER_STRUCT(FLocalExposureParameters, LocalExposure)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, LumBilateralGrid)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BlurredLogLum)

		SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), ThreadGroupSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), ThreadGroupSizeY);
	}
};

IMPLEMENT_GLOBAL_SHADER(FApplyLocalExposureCS, "/Engine/Private/PostProcessLocalExposure.usf", "ApplyLocalExposureCS", SF_Compute);

class FFusionSetupCS : public FGlobalShader
{
public:
	// Changing these numbers requires LocalExposure.usf to be recompiled
	static const uint32 ThreadGroupSizeX = 8;
	static const uint32 ThreadGroupSizeY = 8;

	DECLARE_GLOBAL_SHADER(FFusionSetupCS);
	SHADER_USE_PARAMETER_STRUCT(FFusionSetupCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputTexture)

		SHADER_PARAMETER_STRUCT(FEyeAdaptationParameters, EyeAdaptation)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)

		SHADER_PARAMETER_STRUCT(FLocalExposureParameters, LocalExposure)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputFloat4)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputFloat4_1)

		SHADER_PARAMETER(float, TargetLuminance)

		SHADER_PARAMETER(float, FilmSlope)
		SHADER_PARAMETER(float, FilmToe)
		SHADER_PARAMETER(float, FilmShoulder)
		SHADER_PARAMETER(float, FilmBlackClip)
		SHADER_PARAMETER(float, FilmWhiteClip)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), ThreadGroupSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), ThreadGroupSizeY);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFusionSetupCS, "/Engine/Private/PostProcessLocalExposure.usf", "FusionSetupCS", SF_Compute);

class FFusionBlendCS : public FGlobalShader
{
public:
	// Changing these numbers requires LocalExposure.usf to be recompiled
	static const uint32 ThreadGroupSizeX = 8;
	static const uint32 ThreadGroupSizeY = 8;

	DECLARE_GLOBAL_SHADER(FFusionBlendCS);
	SHADER_USE_PARAMETER_STRUCT(FFusionBlendCS, FGlobalShader);

	class FLaplacianDim : SHADER_PERMUTATION_BOOL("LAPLACIAN");
	using FPermutationDomain = TShaderPermutationDomain<FLaplacianDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FEyeAdaptationParameters, EyeAdaptation)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, WeightTexture)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, CoarserMip)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, CoarserMipTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, PrevResultTexture)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputFloat)

		SHADER_PARAMETER_SAMPLER(SamplerState, TextureSampler)

		SHADER_PARAMETER(FScreenTransform, DispatchThreadToCoarseMipUV)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), ThreadGroupSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), ThreadGroupSizeY);
	}
};

IMPLEMENT_GLOBAL_SHADER(FFusionBlendCS, "/Engine/Private/PostProcessLocalExposure.usf", "FusionBlendCS", SF_Compute);

} //! namespace

static FVector2f GetLocalExposureBilateralGridUVScale(const FIntPoint& ViewRectSize, int32 InputMipBias)
{
	const int32 TileSize = FBuildLocalExposureBilateralGridCS::GetTileSize(InputMipBias);
	const FIntPoint ThreadGroupCount = FBuildLocalExposureBilateralGridCS::GetThreadGroupCount(ViewRectSize, InputMipBias);

	return FVector2f(float(ViewRectSize.X) / TileSize / ThreadGroupCount.X, float(ViewRectSize.Y) / TileSize / ThreadGroupCount.Y);
}

static int32 GetDownsampleQualityInt(EDownsampleQuality DownsampleQuality)
{
	switch (DownsampleQuality)
	{
	case EDownsampleQuality::Low:
		return 1;
	case EDownsampleQuality::High:
		return 2;
	default:
		return 0;
	}
}

FRDGTextureRef AddLocalExposurePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FEyeAdaptationParameters& EyeAdaptationParameters,
	const FScreenPassTextureSlice& SceneColor,
	int32 InputMipBias)
{
	check(SceneColor.IsValid());
	check(InputMipBias >= 0 && InputMipBias <= 1);

	// Bilateral grid requires PF_FloatRGBA UAV. If the format doesn't support it, skip.
	if (!UE::PixelFormat::HasCapabilities(PF_FloatRGBA, EPixelFormatCapabilities::UAV))
	{
		return nullptr;
	}

	const int32 TileSize = FBuildLocalExposureBilateralGridCS::GetTileSize(InputMipBias);
	const FIntPoint ThreadGroupCount = FBuildLocalExposureBilateralGridCS::GetThreadGroupCount(SceneColor.ViewRect.Size(), InputMipBias);
	const FIntPoint NumTiles = ThreadGroupCount;

	FRDGTextureRef BilateralGridTexture;

	RDG_EVENT_SCOPE(GraphBuilder, "LocalExposure");

	{
		const FScreenPassTextureViewport InputViewport(SceneColor);
		const FIntVector TextureExtent = FIntVector(NumTiles.X, NumTiles.Y, FBuildLocalExposureBilateralGridCS::GetHistogramSize());

		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2DArray(
			FIntPoint(TextureExtent.X, TextureExtent.Y),
			PF_FloatRGBA,
			FClearValueBinding::None,
			TexCreate_UAV | TexCreate_ShaderResource,
			TextureExtent.Z);

		BilateralGridTexture = GraphBuilder.CreateTexture(TextureDesc, TEXT("LocalExposure"));

		auto* PassParameters = GraphBuilder.AllocParameters<FBuildLocalExposureBilateralGridCS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->EyeAdaptation = EyeAdaptationParameters;
		PassParameters->Input = GetScreenPassTextureViewportParameters(InputViewport);
		PassParameters->InputSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->InputTexture = SceneColor.TextureSRV;
		PassParameters->BilateralGridRWTexture = GraphBuilder.CreateUAV(BilateralGridTexture);
		PassParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);

		FBuildLocalExposureBilateralGridCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FBuildLocalExposureBilateralGridCS::FHistogramTileSize>(TileSize);

		auto ComputeShader = View.ShaderMap->GetShader<FBuildLocalExposureBilateralGridCS>(PermutationVector);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FLocalExposure %dx%d (CS)", SceneColor.ViewRect.Width(), SceneColor.ViewRect.Height()),
			ERDGPassFlags::Compute,
			ComputeShader,
			PassParameters,
			FIntVector(ThreadGroupCount.X, ThreadGroupCount.Y, 1));
	}

	return BilateralGridTexture;
}

FLocalExposureParameters GetLocalExposureParameters(const FViewInfo& View, const FIntPoint& ViewRectSize, const FEyeAdaptationParameters& EyeAdaptationParameters, int32 InputMipBias)
{
	const FPostProcessSettings& Settings = View.FinalPostProcessSettings;

	const EAutoExposureMethod AutoExposureMethod = GetAutoExposureMethod(View);

	float LocalExposureMiddleGreyExposureCompensation = FMath::Pow(2.0f, View.FinalPostProcessSettings.LocalExposureMiddleGreyBias);

	if (AutoExposureMethod == EAutoExposureMethod::AEM_Manual)
	{
		// when using manual exposure cancel exposure compensation setting and curve from middle grey used by local exposure.
		LocalExposureMiddleGreyExposureCompensation /= (EyeAdaptationParameters.Scalars.ExposureCompensationSettings * EyeAdaptationParameters.Scalars.ExposureCompensationCurve);
	}

	const FVector2f LocalExposureBilateralGridUVScale = GetLocalExposureBilateralGridUVScale(ViewRectSize, InputMipBias);

	float HighlightContrast = Settings.LocalExposureHighlightContrastScale;
	float ShadowContrast = Settings.LocalExposureShadowContrastScale;

	const float AverageSceneLuminance = View.GetLastAverageSceneLuminance();
	if (AverageSceneLuminance > 0)
	{
		const float LuminanceMax = LuminanceMaxFromLensAttenuation();
		// We need the Log2(0.18) to convert from average luminance to saturation luminance
		const float LuminanceEV100 = LuminanceToEV100(LuminanceMax, AverageSceneLuminance) + FMath::Log2(1.0f / 0.18f);

		if (View.GetPostProcessRenderInputs().LocalExposureHighlightContrastCurve.IsSet())
		{
			HighlightContrast *= View.GetPostProcessRenderInputs().LocalExposureHighlightContrastCurve->Eval(LuminanceEV100);
		}

		if (View.GetPostProcessRenderInputs().LocalExposureShadowContrastCurve.IsSet())
		{
			ShadowContrast *= View.GetPostProcessRenderInputs().LocalExposureShadowContrastCurve->Eval(LuminanceEV100);
		}
	}

	if (View.FinalPostProcessSettings.LocalExposureMethod == ELocalExposureMethod::Fusion)
	{
		const float HighlightEV = FMath::Lerp<float>(6, 0, HighlightContrast);
		HighlightContrast = FMath::Pow(2, -HighlightEV);

		const float ShadowEV = FMath::Lerp<float>(6, 0, ShadowContrast);
		ShadowContrast = FMath::Pow(2, ShadowEV);
	}

	FLocalExposureParameters Parameters;
	Parameters.HighlightContrastScale = HighlightContrast;
	Parameters.ShadowContrastScale = ShadowContrast;
	Parameters.DetailStrength = Settings.LocalExposureDetailStrength;
	Parameters.BlurredLuminanceBlend = Settings.LocalExposureBlurredLuminanceBlend;
	Parameters.MiddleGreyExposureCompensation = LocalExposureMiddleGreyExposureCompensation;
	Parameters.BilateralGridUVScale = LocalExposureBilateralGridUVScale;
	Parameters.HighlightThreshold = Settings.LocalExposureHighlightThreshold;
	Parameters.ShadowThreshold = Settings.LocalExposureShadowThreshold;
	Parameters.HighlightThresholdHigh = Parameters.HighlightThreshold + 1.0f / FMath::Max(1.0f - Settings.LocalExposureHighlightThresholdStrength, UE_SMALL_NUMBER);
	Parameters.ShadowThresholdHigh = Parameters.ShadowThreshold + 1.0f / FMath::Max(1.0f - Settings.LocalExposureShadowThresholdStrength, UE_SMALL_NUMBER);

	return Parameters;
}

FRDGTextureRef AddLocalExposureBlurredLogLuminancePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FEyeAdaptationParameters& EyeAdaptationParameters,
	FScreenPassTextureSlice InputTexture)
{
	check(InputTexture.IsValid());

	RDG_EVENT_SCOPE(GraphBuilder, "LocalExposure - Blurred Luminance");

	FRDGTextureRef GaussianLumSetupTexture;

	// Copy log luminance to temporary texture
	{
		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(
			InputTexture.ViewRect.Size(),
			PF_R16F,
			FClearValueBinding::None,
			TexCreate_UAV | TexCreate_ShaderResource);

		GaussianLumSetupTexture = GraphBuilder.CreateTexture(TextureDesc, TEXT("GaussianLumSetupTexture"));

		auto* PassParameters = GraphBuilder.AllocParameters<FSetupLogLuminanceCS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->EyeAdaptation = EyeAdaptationParameters;
		PassParameters->Input = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(InputTexture));
		PassParameters->InputTexture = InputTexture.TextureSRV;
		PassParameters->OutputFloat = GraphBuilder.CreateUAV(GaussianLumSetupTexture);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("SetupLogLuminance %dx%d", GaussianLumSetupTexture->Desc.Extent.X, GaussianLumSetupTexture->Desc.Extent.Y),
			ERDGPassFlags::Compute,
			View.ShaderMap->GetShader<FSetupLogLuminanceCS>(),
			PassParameters,
			FComputeShaderUtils::GetGroupCount(GaussianLumSetupTexture->Desc.Extent, FIntPoint(FSetupLogLuminanceCS::ThreadGroupSizeX, FSetupLogLuminanceCS::ThreadGroupSizeY)));
	}

	FRDGTextureRef GaussianTexture;

	{
		FGaussianBlurInputs GaussianBlurInputs;
		GaussianBlurInputs.NameX = TEXT("LocalExposureGaussianX");
		GaussianBlurInputs.NameY = TEXT("LocalExposureGaussianY");
		GaussianBlurInputs.Filter = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(GaussianLumSetupTexture));
		GaussianBlurInputs.TintColor = FLinearColor::White;
		GaussianBlurInputs.CrossCenterWeight = FVector2f::ZeroVector;
		GaussianBlurInputs.KernelSizePercent = View.FinalPostProcessSettings.LocalExposureBlurredLuminanceKernelSizePercent;
		GaussianBlurInputs.UseMirrorAddressMode = true;

		GaussianTexture = AddGaussianBlurPass(GraphBuilder, View, GaussianBlurInputs).Texture;
	}

	return GaussianTexture;
}

void AddApplyLocalExposurePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FEyeAdaptationParameters& EyeAdaptationParameters,
	FRDGBufferRef EyeAdaptationBuffer,
	const FLocalExposureParameters& LocalExposureParamaters,
	FRDGTextureRef LocalExposureTexture,
	FRDGTextureRef BlurredLogLuminanceTexture,
	FScreenPassTextureSlice Input,
	FScreenPassTextureSlice Output,
	ERDGPassFlags PassFlags)
{
	check(Input.IsValid() && Output.IsValid());
	check(PassFlags == ERDGPassFlags::Compute || PassFlags == ERDGPassFlags::AsyncCompute);

	RDG_EVENT_SCOPE(GraphBuilder, "LocalExposure - Apply");

	auto* PassParameters = GraphBuilder.AllocParameters<FApplyLocalExposureCS::FParameters>();
	PassParameters->View = View.ViewUniformBuffer;
	PassParameters->Input = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input));
	PassParameters->Output = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));

	PassParameters->InputTexture = Input.TextureSRV;
	{
		FRDGTextureUAVDesc OutputDesc(Output.TextureSRV->Desc.Texture);
		if (Output.TextureSRV->Desc.Texture->Desc.IsTextureArray())
		{
			OutputDesc.DimensionOverride = ETextureDimension::Texture2D;
			OutputDesc.FirstArraySlice = Output.TextureSRV->Desc.FirstArraySlice;
			OutputDesc.NumArraySlices = 1;
		}

		PassParameters->OutputFloat4 = GraphBuilder.CreateUAV(OutputDesc);
	}

	PassParameters->EyeAdaptation = EyeAdaptationParameters;
	PassParameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(EyeAdaptationBuffer);

	PassParameters->LocalExposure = LocalExposureParamaters;
	PassParameters->LumBilateralGrid = LocalExposureTexture;
	PassParameters->BlurredLogLum = BlurredLogLuminanceTexture;

	PassParameters->TextureSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("ApplyLocalExposure %dx%d", Output.ViewRect.Width(), Output.ViewRect.Height()),
		PassFlags,
		View.ShaderMap->GetShader<FApplyLocalExposureCS>(),
		PassParameters,
		FComputeShaderUtils::GetGroupCount(Output.ViewRect.Size(), FIntPoint(FApplyLocalExposureCS::ThreadGroupSizeX, FApplyLocalExposureCS::ThreadGroupSizeY)));
}

FExposureFusionData AddLocalExposureFusionPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FEyeAdaptationParameters& EyeAdaptationParameters,
	FRDGBufferRef EyeAdaptationBuffer,
	const FLocalExposureParameters& LocalExposureParamaters,
	FScreenPassTextureSlice Input)
{
	check(Input.IsValid());

	RDG_EVENT_SCOPE(GraphBuilder, "LocalExposure - Fusion");

	FScreenPassTexture LumTexture;
	FScreenPassTexture WeightTexture;

	{
		const FRDGTextureDesc& InputDesc = Input.TextureSRV->GetParent()->Desc;

		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(
			InputDesc.Extent,
			PF_FloatRGB,
			FClearValueBinding::None,
			TexCreate_UAV | TexCreate_ShaderResource);

		// output uses same viewport as input
		LumTexture = FScreenPassTexture(GraphBuilder.CreateTexture(TextureDesc, TEXT("LocalExposureLumTexture")), Input.ViewRect);
		WeightTexture = FScreenPassTexture(GraphBuilder.CreateTexture(TextureDesc, TEXT("LocalExposureWeightTexture")), Input.ViewRect);

		auto* PassParameters = GraphBuilder.AllocParameters<FFusionSetupCS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->EyeAdaptation = EyeAdaptationParameters;
		PassParameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(EyeAdaptationBuffer);
		PassParameters->LocalExposure = LocalExposureParamaters;
		PassParameters->Input = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input));
		PassParameters->InputTexture = Input.TextureSRV;
		PassParameters->Output = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(LumTexture));
		PassParameters->OutputFloat4 = GraphBuilder.CreateUAV(LumTexture.Texture);
		PassParameters->OutputFloat4_1 = GraphBuilder.CreateUAV(WeightTexture.Texture);
		PassParameters->TargetLuminance = CVarExposureFusionTargetLuminance.GetValueOnRenderThread();

		const FPostProcessSettings& Settings = View.FinalPostProcessSettings;

		PassParameters->FilmSlope = Settings.FilmSlope;
		PassParameters->FilmToe = Settings.FilmToe;
		PassParameters->FilmShoulder = Settings.FilmShoulder;
		PassParameters->FilmBlackClip = Settings.FilmBlackClip;
		PassParameters->FilmWhiteClip = Settings.FilmWhiteClip;

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FusionSetup %dx%d", Input.ViewRect.Width(), Input.ViewRect.Height()),
			ERDGPassFlags::Compute,
			View.ShaderMap->GetShader<FFusionSetupCS>(),
			PassParameters,
			FComputeShaderUtils::GetGroupCount(Input.ViewRect.Size(), FIntPoint(FFusionSetupCS::ThreadGroupSizeX, FFusionSetupCS::ThreadGroupSizeY)));
	}

	const bool bLogLumaInAlpha = false;

	const uint32 MaxMips = FMath::Log2(float(FMath::Min(LumTexture.Texture->Desc.Extent.X, LumTexture.Texture->Desc.Extent.Y))) + 1;
	const uint32 NumMips = FMath::Clamp((uint32)CVarExposureFusionNumLevels.GetValueOnRenderThread(), 1, MaxMips);

	FTextureDownsampleChain LumChain;
	LumChain.Init(
		GraphBuilder, View,
		EyeAdaptationParameters,
		FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, LumTexture),
		EDownsampleQuality::High,
		NumMips,
		bLogLumaInAlpha);

	FTextureDownsampleChain WeightChain;
	WeightChain.Init(
		GraphBuilder, View,
		EyeAdaptationParameters,
		FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, WeightTexture),
		EDownsampleQuality::High,
		NumMips,
		bLogLumaInAlpha);

	FScreenPassTexture Output;

	FScreenPassTextureSlice CoarserMip;

	for(int32 Index = NumMips - 1; Index >= 0; --Index)
	{
		FScreenPassTextureSlice CurrentLum = LumChain.GetTexture(Index);
		FScreenPassTextureSlice CurrentWeight = WeightChain.GetTexture(Index);

		FRDGTextureSRVRef PrevResult = Output.IsValid() ? GraphBuilder.CreateSRV(Output.Texture) : nullptr;

		{
			FRDGTextureDesc OutputDesc = CurrentLum.TextureSRV->GetParent()->Desc;
			OutputDesc.Reset();
			OutputDesc.Flags |= TexCreate_UAV;

			// output uses same viewport as mip
			Output = FScreenPassTexture(GraphBuilder.CreateTexture(OutputDesc, TEXT("LocalExposureResult")), CurrentLum.ViewRect);
		}

		auto* PassParameters = GraphBuilder.AllocParameters<FFusionBlendCS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->EyeAdaptation = EyeAdaptationParameters;
		PassParameters->InputTexture = CurrentLum.TextureSRV;
		PassParameters->WeightTexture = CurrentWeight.TextureSRV;
		if (CoarserMip.IsValid())
		{
			PassParameters->DispatchThreadToCoarseMipUV =
				FScreenTransform::DispatchThreadIdToViewportUV(Output.ViewRect) *
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(CoarserMip), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
			PassParameters->CoarserMip = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(CoarserMip));
			PassParameters->CoarserMipTexture = CoarserMip.TextureSRV;
		}
		PassParameters->PrevResultTexture = PrevResult;
		PassParameters->Output = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));
		PassParameters->OutputFloat = GraphBuilder.CreateUAV(Output.Texture);
		PassParameters->TextureSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

		FFusionBlendCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FFusionBlendCS::FLaplacianDim>(PrevResult != nullptr);

		auto ComputeShader = View.ShaderMap->GetShader<FFusionBlendCS>(PermutationVector);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FusionBlend %dx%d", Output.ViewRect.Width(), Output.ViewRect.Height()),
			ERDGPassFlags::Compute,
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(Output.ViewRect.Size(), FIntPoint(FFusionBlendCS::ThreadGroupSizeX, FFusionBlendCS::ThreadGroupSizeY)));

		CoarserMip = CurrentLum;
	}

	FExposureFusionData OutputData;
	OutputData.Result = Output;
	OutputData.Exposures = LumTexture;
	OutputData.Weights = WeightTexture;

	return MoveTemp(OutputData);
}