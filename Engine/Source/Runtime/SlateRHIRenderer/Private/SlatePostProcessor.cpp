// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlatePostProcessor.h"
#include "SlateShaders.h"
#include "RendererUtils.h"
#include "HDRHelper.h"
#include "Interfaces/SlateRHIRenderingPolicyInterface.h"

//////////////////////////////////////////////////////////////////////////

CSV_DECLARE_CATEGORY_MODULE_EXTERN(SLATECORE_API, Slate);

static int32 SlatePostBlurDualKawaseFilterEnable = 1;
static float SlatePostBlurStrengthOverride = 0.f;

FAutoConsoleVariableRef CVarSlatePostBlurUseDualKawaseFilter(
	TEXT("UI.SlatePostBlurUseDualKawaseFilter"),
	SlatePostBlurDualKawaseFilterEnable,
	TEXT("Toggles between the old Gaussian blur implementation (0) and the new optimized Dual Kawase filter blur implementation (1)"));

FAutoConsoleVariableRef CVarSlatePostBlurStrengthOverride(
	TEXT("UI.SlatePostBlurStrengthOverride"),
	SlatePostBlurStrengthOverride,
	TEXT("Globally overrides the blur strength for all Slate post process blurs (0 = no override)"));

// Reads the render-thread shadow so pass setup agrees with direct GetValueOnRenderThread reads of the
// same cvar in the frame a change is applied.
float GetSlateHDRUILevel()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.HDR.UI.Level"));
	return CVar ? CVar->GetValueOnRenderThread() : 1.0f;
}

float GetSlateHDRCompositeUILuminance(float HDRPaperWhiteInNits, float MaxLuminance)
{
	return HDRGetUILuminance(HDRPaperWhiteInNits, MaxLuminance);
}

int32 GetSlateHDRUICompositeEOTF()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.HDR.UI.CompositeEOTF"));
	return CVar ? CVar->GetValueOnRenderThread() : 0;
}

float GetSlateHDRUICompositeEOTFGamma()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.HDR.UI.CompositeEOTF.Gamma"));
	return CVar ? CVar->GetValueOnRenderThread() : 2.4f;
}

int32 GetSlateHDRUICompositeBlend()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.HDR.UI.CompositeBlend"));
	return CVar ? CVar->GetValueOnRenderThread() : 0;
}

float GetSlateHDRUICompositeBlendGamma()
{
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.HDR.UI.CompositeBlend.Gamma"));
	return CVar ? CVar->GetValueOnRenderThread() : 2.4f;
}

ETextureCreateFlags GetSlateTransientRenderTargetFlags()
{
	return ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::FastVRAM
		// Avoid fast clear metadata when this flag is set, since we'd otherwise have to clear transient render targets instead of discard.
#if PLATFORM_REQUIRES_TYPELESS_RESOURCE_DISCARD_WORKAROUND
		| ETextureCreateFlags::NoFastClear
#endif
		;
}

ETextureCreateFlags GetSlateTransientDepthStencilFlags()
{
	return ETextureCreateFlags::DepthStencilTargetable | ETextureCreateFlags::FastVRAM;
}

//////////////////////////////////////////////////////////////////////////

// Pixel shader to composite UI over HDR buffer prior to doing a blur
class FCompositeHDRForBlurPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FCompositeHDRForBlurPS);
	SHADER_USE_PARAMETER_STRUCT(FCompositeHDRForBlurPS, FGlobalShader);

	class FUseSRGBEncoding : SHADER_PERMUTATION_BOOL("SCRGB_ENCODING");
	class FUseSRGBGamma : SHADER_PERMUTATION_BOOL("SRGB_GAMMA");
	class FSDRScene : SHADER_PERMUTATION_BOOL("SDR_SCENE");
	using FPermutationDomain = TShaderPermutationDomain<FUseSRGBEncoding, FUseSRGBGamma, FSDRScene>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UITexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UIWriteMaskTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, UISampler)
		SHADER_PARAMETER(float, UILevel)
		SHADER_PARAMETER(float, UILuminance)
		SHADER_PARAMETER(int32, UICompositeEOTF)
		SHADER_PARAMETER(float, UICompositeEOTFGamma)
		SHADER_PARAMETER(int32, UICompositeBlend)
		SHADER_PARAMETER(float, UICompositeBlendGamma)
		SHADER_PARAMETER(float, UICompositeBlendInvGamma)
		SHADER_PARAMETER(FVector2f, UITextureSize)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		// An SDR scene takes no HDR conversion, so the HDR options don't apply to it.
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return !PermutationVector.Get<FSDRScene>() || (!PermutationVector.Get<FUseSRGBEncoding>() && !PermutationVector.Get<FUseSRGBGamma>());
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("COMPOSITE_UI_FOR_BLUR_PS"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FCompositeHDRForBlurPS, "/Engine/Private/CompositeUIPixelShader.usf", "CompositeUIForBlur", SF_Pixel);

struct FSlateCompositeHDRForBlurPassInputs
{
	FIntRect InputRect;
	FRDGTexture* InputCompositeTexture;
	FRDGTexture* InputTexture;
	FIntPoint OutputExtent;
	float HDRPaperWhiteInNits;
	float HDRMaximumLuminanceInNits;
	bool bSRGBGamma;
	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;

	// Optional: composite directly into this texture (e.g. a post buffer) instead of a transient render target,
	// in which case OutputExtent is unused.
	FScreenPassTexture Output;
	ERenderTargetLoadAction OutputLoadAction = ERenderTargetLoadAction::ELoad;
};

FScreenPassTexture AddSlateCompositeHDRForBlurPass(FRDGBuilder& GraphBuilder, const FSlateCompositeHDRForBlurPassInputs& Inputs)
{
	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	FRDGTexture* UIWriteMaskTexture = nullptr;

	if (RHISupportsRenderTargetWriteMask(GMaxRHIShaderPlatform))
	{
		FRenderTargetWriteMask::Decode(GraphBuilder, ShaderMap, MakeArrayView({ Inputs.InputCompositeTexture }), UIWriteMaskTexture, TexCreate_None, TEXT("UIRTWriteMask"));
	}

	const bool bSRGBGamma = Inputs.bSRGBGamma && !Inputs.bSceneIsSDR;
	const EPixelFormat OutputFormat = Inputs.bSceneIsSDR
		? Inputs.InputTexture->Desc.Format
		: bSRGBGamma ? PF_A2B10G10R10 : PF_FloatR11G11B10;
	const FScreenPassRenderTarget Output = Inputs.Output.IsValid()
		? FScreenPassRenderTarget(Inputs.Output, Inputs.OutputLoadAction)
		: FScreenPassRenderTarget(
			GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(Inputs.OutputExtent, OutputFormat, FClearValueBinding::Black, GetSlateTransientRenderTargetFlags()),
				TEXT("CompositeHDRUI")),
			ERenderTargetLoadAction::ENoAction);

	const FScreenPassTextureViewport InputViewport = FScreenPassTextureViewport(Inputs.InputCompositeTexture, Inputs.InputRect);
	const FScreenPassTextureViewport OutputViewport = FScreenPassTextureViewport(Output);

	// Composite before resizing: filtering scene and UI separately changes the result.
	if (Inputs.bSceneIsSDR && Inputs.Output.IsValid() && OutputViewport.Rect.Size() != Inputs.InputRect.Size())
	{
		FSlateCompositeHDRForBlurPassInputs UnscaledInputs = Inputs;
		UnscaledInputs.OutputExtent = Inputs.InputRect.Size();
		UnscaledInputs.Output = FScreenPassTexture();
		const FScreenPassTexture UnscaledComposite = AddSlateCompositeHDRForBlurPass(GraphBuilder, UnscaledInputs);

		FCopyRectPS::FParameters* ResampleParameters = GraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
		ResampleParameters->InputTexture = UnscaledComposite.Texture;
		ResampleParameters->InputSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
		ResampleParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FCopyRectPS> ResampleShader(ShaderMap);
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("ResampleCompositeUI"), FeatureLevel, OutputViewport, FScreenPassTextureViewport(UnscaledComposite), ResampleShader, ResampleParameters);
		return Output;
	}

	FCompositeHDRForBlurPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FCompositeHDRForBlurPS::FUseSRGBEncoding>(!Inputs.bSceneIsSDR && Inputs.InputTexture->Desc.Format == PF_FloatRGBA);
	PermutationVector.Set<FCompositeHDRForBlurPS::FUseSRGBGamma>(bSRGBGamma);
	PermutationVector.Set<FCompositeHDRForBlurPS::FSDRScene>(Inputs.bSceneIsSDR);

	FCompositeHDRForBlurPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositeHDRForBlurPS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	PassParameters->SceneTexture = Inputs.InputTexture;
	PassParameters->UITexture = Inputs.InputCompositeTexture;
	PassParameters->UIWriteMaskTexture = UIWriteMaskTexture;
	PassParameters->UISampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	PassParameters->UITextureSize = InputViewport.Extent;
	const float UILevel = GetSlateHDRUILevel();
	static const IConsoleVariable* const CVarHDRDisplayOverrideOSMaxLuminance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.Display.OverrideOSMaxLuminance"));
	const float MaxLuminance = CVarHDRDisplayOverrideOSMaxLuminance->GetBool()
			? HDRGetDisplayMaximumLuminance()
			: Inputs.HDRMaximumLuminanceInNits;
	PassParameters->UILevel = UILevel;
	PassParameters->UILuminance = GetSlateHDRCompositeUILuminance(Inputs.HDRPaperWhiteInNits, MaxLuminance);
	PassParameters->UICompositeEOTF = GetSlateHDRUICompositeEOTF();
	PassParameters->UICompositeEOTFGamma = GetSlateHDRUICompositeEOTFGamma();
	PassParameters->UICompositeBlend = GetSlateHDRUICompositeBlend();
	const float UICompositeBlendGamma = GetSlateHDRUICompositeBlendGamma();
	PassParameters->UICompositeBlendGamma = UICompositeBlendGamma;
	PassParameters->UICompositeBlendInvGamma = 1.f / UICompositeBlendGamma;

	TShaderMapRef<FCompositeHDRForBlurPS> PixelShader(ShaderMap, PermutationVector);
	AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("CompositeHDR"), FeatureLevel, OutputViewport, InputViewport, PixelShader, PassParameters);
	return Output;
}

//////////////////////////////////////////////////////////////////////////

class FSlatePostProcessDirectResamplePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSlatePostProcessDirectResamplePS);
	SHADER_USE_PARAMETER_STRUCT(FSlatePostProcessDirectResamplePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ElementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ElementTextureSampler)
		SHADER_PARAMETER(FVector4f, UVBounds)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FSlatePostProcessDirectResamplePS, "/Engine/Private/SlatePostProcessPixelShader.usf", "Resample1Main", SF_Pixel);

class FSlatePostProcessResample2x2PS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSlatePostProcessResample2x2PS);
	SHADER_USE_PARAMETER_STRUCT(FSlatePostProcessResample2x2PS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ElementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ElementTextureSampler)
		SHADER_PARAMETER(FVector4f, ShaderParams)
		SHADER_PARAMETER(FVector4f, UVBounds)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FSlatePostProcessResample2x2PS, "/Engine/Private/SlatePostProcessPixelShader.usf", "Resample2x2Main", SF_Pixel);

struct FSlatePostProcessDownsamplePassInputs
{
	FScreenPassTexture InputTexture;
	FIntPoint OutputExtent;
	uint32 Downscale;
};

FScreenPassTexture AddSlatePostProcessDownsamplePass(FRDGBuilder& GraphBuilder, const FSlatePostProcessDownsamplePassInputs& Inputs)
{
	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const FScreenPassRenderTarget Output(
		GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Inputs.OutputExtent, Inputs.InputTexture.Texture->Desc.Format, FClearValueBinding::None, GetSlateTransientRenderTargetFlags()), TEXT("DownsampleUI")),
		ERenderTargetLoadAction::ENoAction);

	const FScreenPassTextureViewport InputViewport(Inputs.InputTexture);
	// This ensures that if input resolution is not divisible by the Downscale, we actually scale exactly Downscale x Downscale pixels into one and pad the last row and column rather than just fitting to the rounded dimensions.
	const FScreenPassTextureViewport ProportionalInputViewport(Inputs.InputTexture.Texture, FIntRect(Inputs.InputTexture.ViewRect.Min, Inputs.InputTexture.ViewRect.Min + FIntPoint(Inputs.Downscale) * Inputs.OutputExtent));
	// Input parameters are still computed from actual InputViewport, otherwise pixels from outside the viewport get blended into the last row and column.
	const FScreenPassTextureViewportParameters InputParameters = GetScreenPassTextureViewportParameters(InputViewport);
	const FScreenPassTextureViewport OutputViewport(Output);

	if (Inputs.Downscale <= 2) // Only take 1 sample for 2x downscale
	{
		TShaderMapRef<FSlatePostProcessDirectResamplePS> PixelShader(ShaderMap);
		FSlatePostProcessDirectResamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessDirectResamplePS::FParameters>();
		PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
		PassParameters->ElementTexture = Inputs.InputTexture.Texture;
		PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
		PassParameters->UVBounds = FVector4f(InputParameters.UVViewportBilinearMin, InputParameters.UVViewportBilinearMax);
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DownsampleUI"), FeatureLevel, OutputViewport, ProportionalInputViewport, PixelShader, PassParameters);
	}
	else // 4 samples for >2x downscale (not enough for >4x !)
	{
		const float OffsetFactor = Inputs.Downscale == 3 ? 2.f/3.f : 1.f;
		TShaderMapRef<FSlatePostProcessResample2x2PS> PixelShader(ShaderMap);
		FSlatePostProcessResample2x2PS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessResample2x2PS::FParameters>();
		PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
		PassParameters->ElementTexture = Inputs.InputTexture.Texture;
		PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
		PassParameters->ShaderParams = FVector4f(OffsetFactor * InputParameters.ExtentInverse.X, OffsetFactor * InputParameters.ExtentInverse.Y, 0.0f, 0.0f);
		PassParameters->UVBounds = FVector4f(InputParameters.UVViewportBilinearMin, InputParameters.UVViewportBilinearMax);
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DownsampleUI"), FeatureLevel, OutputViewport, ProportionalInputViewport, PixelShader, PassParameters);
	}

	return Output;
}

//////////////////////////////////////////////////////////////////////////

enum class ESlatePostProcessUpsampleOutputFormat
{
	SDR = 0,
	HDR_SCRGB,
	HDR_PQ10,
	// Unconverted like SDR, but also resets the separate UI texture through a second render target.
	SDR_COMPOSITE,
	MAX
};

/** The output format for a pass that writes the scene and resets the separate UI texture over the same area. */
static ESlatePostProcessUpsampleOutputFormat GetSlateSceneWriteBackOutputFormat(const FRDGTexture* SceneTexture, bool bSceneIsSDR)
{
	if (bSceneIsSDR)
	{
		return ESlatePostProcessUpsampleOutputFormat::SDR_COMPOSITE;
	}

	return SceneTexture->Desc.Format == PF_FloatRGBA
		? ESlatePostProcessUpsampleOutputFormat::HDR_SCRGB
		: ESlatePostProcessUpsampleOutputFormat::HDR_PQ10;
}

class FSlatePostProcessUpsamplePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSlatePostProcessUpsamplePS);
	SHADER_USE_PARAMETER_STRUCT(FSlatePostProcessUpsamplePS, FGlobalShader);

	class FUpsampleOutputFormat : SHADER_PERMUTATION_ENUM_CLASS("UPSAMPLE_OUTPUT_FORMAT", ESlatePostProcessUpsampleOutputFormat);
	// When not None, the pass combines the composited scene+UI with a UI material's tint before encoding (see AddSlateSceneTintWriteBackPass).
	class FSceneTintBlend : SHADER_PERMUTATION_ENUM_CLASS("SCENE_TINT_BLEND", ESlateSceneTintMode);
	using FPermutationDomain = TShaderPermutationDomain<FUpsampleOutputFormat, FSceneTintBlend>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ElementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ElementTextureSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneTintTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UnblurredCompositeTexture)
		SHADER_PARAMETER(FVector4f, UnblurredCompositeUVScaleBias)
		SHADER_PARAMETER_SAMPLER(SamplerState, SceneTintTextureSampler)
		SHADER_PARAMETER(int32, UICompositeEOTF)
		SHADER_PARAMETER(float, UICompositeEOTFGamma)
		SHADER_PARAMETER(int32, UICompositeBlend)
		SHADER_PARAMETER(float, UICompositeBlendGamma)
		SHADER_PARAMETER(float, UICompositeBlendInvGamma)
		SHADER_PARAMETER(uint32, bSceneTintIsCoverage)
		SHADER_PARAMETER(float, UILuminance)
		SHADER_PARAMETER(float, MaxLuminanceOver80)
		SHADER_PARAMETER(FVector4f, ShaderParams)
		SHADER_PARAMETER(FVector4f, ShaderParams2)
		SHADER_PARAMETER(FVector2f, UpsampleUVViewportMin)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FSlatePostProcessUpsamplePS, "/Engine/Private/SlatePostProcessPixelShader.usf", "UpsampleMain", SF_Pixel);

struct FSlatePostProcessUpsampleInputs
{
	FScreenPassTexture InputTexture;
	FRDGTexture* OutputTextureToClear = nullptr;
	FRDGTexture* OutputTexture = nullptr;
	ERenderTargetLoadAction OutputLoadAction = ERenderTargetLoadAction::ELoad;

	const FSlateClippingOp* ClippingOp = nullptr;
	const FDepthStencilBinding* ClippingStencilBinding = nullptr;
	FIntRect ClippingElementsViewRect;

	FIntRect OutputRect;
	FVector4f CornerRadius = FVector4f::Zero();

	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;

	// SDR scene only: the unblurred scene + UI, with its view rect starting where OutputRect does. The output keeps it outside the rounded shape.
	FScreenPassTexture UnblurredComposite;
};

void AddSlatePostProcessUpsamplePass(FRDGBuilder& GraphBuilder, const FSlatePostProcessUpsampleInputs& Inputs)
{
	FSlatePostProcessUpsamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessUpsamplePS::FParameters>();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(Inputs.OutputTexture, Inputs.OutputLoadAction);

	if (Inputs.ClippingStencilBinding)
	{
		PassParameters->RenderTargets.DepthStencil = *Inputs.ClippingStencilBinding;
	}
	
	ESlatePostProcessUpsampleOutputFormat OutputFormat = ESlatePostProcessUpsampleOutputFormat::SDR;

	// HDR encoding and punching out the composited UI (RT1) only happen on the main backbuffer blur, which writes
	// back to the HDR display target. Slate post buffers are SDR sRGB and never punch out, so they use the SDR path
	// even when an HDR scene was composited into the blur input.
	if (Inputs.OutputTextureToClear)
	{
		OutputFormat = GetSlateSceneWriteBackOutputFormat(Inputs.OutputTexture, Inputs.bSceneIsSDR);
		PassParameters->RenderTargets[1] = FRenderTargetBinding(Inputs.OutputTextureToClear, ERenderTargetLoadAction::ELoad);
	}

	FSlatePostProcessUpsamplePS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FSlatePostProcessUpsamplePS::FUpsampleOutputFormat>(OutputFormat);
	PermutationVector.Set<FSlatePostProcessUpsamplePS::FSceneTintBlend>(ESlateSceneTintMode::None);

	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(ShaderMap);
	TShaderMapRef<FSlatePostProcessUpsamplePS> PixelShader(ShaderMap, PermutationVector);

	const FScreenPassTextureViewport InputViewport(Inputs.InputTexture);
	const FScreenPassTextureViewport OutputViewport(Inputs.OutputTexture, Inputs.OutputRect);
	const FScreenPassTextureViewportParameters InputParameters = GetScreenPassTextureViewportParameters(InputViewport);

	PassParameters->ElementTexture = Inputs.InputTexture.Texture;
	// Equal sizes means a 1:1 texel mapping (the rects may still be offset from each other), so point sampling is exact.
	PassParameters->ElementTextureSampler = Inputs.InputTexture.ViewRect.Size() == Inputs.OutputRect.Size()
		? TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI()
		: TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	PassParameters->ShaderParams = FVector4f(InputParameters.ViewportSize, InputParameters.UVViewportSize);
	PassParameters->ShaderParams2 = Inputs.CornerRadius;
	PassParameters->UpsampleUVViewportMin = InputParameters.UVViewportMin;
	if (Inputs.UnblurredComposite.IsValid())
	{
		const FVector2f InvExtent = FVector2f::One() / FVector2f(Inputs.UnblurredComposite.Texture->Desc.Extent);
		PassParameters->UnblurredCompositeTexture = Inputs.UnblurredComposite.Texture;
		PassParameters->UnblurredCompositeUVScaleBias = FVector4f(FVector2f(Inputs.OutputRect.Size()) * InvExtent, FVector2f(Inputs.UnblurredComposite.ViewRect.Min) * InvExtent);
	}

	// RT0: overwrite when no rounded corners (skip dst read), alpha blend otherwise
	// RT1 (punch-out only): reset UI render target by (1 - src.a). Omit the RT1 slot when not punching out so the
	// blend state matches the bound render targets and the shader's output count.
	// An SDR scene applies the rounded shape in the shader, so the UI under its edge is not composited a second time.
	const bool bCornerRadius = Inputs.CornerRadius != FVector4f::Zero() && OutputFormat != ESlatePostProcessUpsampleOutputFormat::SDR_COMPOSITE;
	FRHIBlendState* BlendState = nullptr;
	if (Inputs.OutputTextureToClear)
	{
		BlendState = !bCornerRadius
			? TStaticBlendState<
				CW_RGBA, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
				CW_RGBA, BO_Add, BF_Zero, BF_Zero, BO_Add, BF_Zero, BF_Zero>::GetRHI()
			: TStaticBlendState<
				CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha,
				CW_RGBA, BO_Add, BF_Zero, BF_InverseSourceAlpha, BO_Add, BF_Zero, BF_InverseSourceAlpha>::GetRHI();
	}
	else
	{
		BlendState = !bCornerRadius
			? TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero>::GetRHI()
			: TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
	}

	FScreenPassPipelineState PipelineState(VertexShader, PixelShader, BlendState);
	GetSlateClippingPipelineState(Inputs.ClippingOp, PipelineState.DepthStencilState, PipelineState.StencilRef);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Upsample"),
		PassParameters,
		ERDGPassFlags::Raster,
		[OutputViewport, InputViewport, ClippingElementsViewRect = Inputs.ClippingElementsViewRect, PipelineState, PixelShader, ClippingOp = Inputs.ClippingOp, PassParameters](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		if (ClippingOp && ClippingOp->Method == EClippingMethod::Stencil)
		{
			// Stencil clipping quads have their own viewport.
			RHICmdList.SetViewport(ClippingElementsViewRect.Min.X, ClippingElementsViewRect.Min.Y, 0.0f, ClippingElementsViewRect.Max.X, ClippingElementsViewRect.Max.Y, 1.0f);

			// Stencil clipping will issue its own draw calls.
			SetSlateClipping(RHICmdList, ClippingOp, ClippingElementsViewRect);
		}

		RHICmdList.SetViewport(OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, 0.0f, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y, 1.0f);

		// Bound the oversized triangle explicitly; RHI-generated scissors may extend outside the texture.
		FIntRect ScissorBounds = OutputViewport.Rect;
		ScissorBounds.Clip(FIntRect(FIntPoint::ZeroValue, OutputViewport.Extent));

		if (ClippingOp && ClippingOp->Method == EClippingMethod::Scissor)
		{
			ScissorBounds.Clip(ClippingElementsViewRect);
			SetSlateClipping(RHICmdList, ClippingOp, ScissorBounds);
		}
		else
		{
			RHICmdList.SetScissorRect(true, ScissorBounds.Min.X, ScissorBounds.Min.Y, ScissorBounds.Max.X, ScissorBounds.Max.Y);
		}

		SetScreenPassPipelineState(RHICmdList, PipelineState);
		SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
		DrawScreenPass_PostSetup(RHICmdList, FScreenPassViewInfo(), OutputViewport, InputViewport, PipelineState, EScreenPassDrawFlags::None);
	});
}

//////////////////////////////////////////////////////////////////////////

class FSlatePostProcessOptimizedKawaseUpsamplePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSlatePostProcessOptimizedKawaseUpsamplePS);
	SHADER_USE_PARAMETER_STRUCT(FSlatePostProcessOptimizedKawaseUpsamplePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ElementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ElementTextureSampler)
		SHADER_PARAMETER(FVector4f, ShaderParams)
		SHADER_PARAMETER(FVector4f, ShaderParams2)
		SHADER_PARAMETER(FVector4f, UVBounds)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FSlatePostProcessOptimizedKawaseUpsamplePS, "/Engine/Private/SlatePostProcessPixelShader.usf", "OptimizedKawaseUpsampleMain", SF_Pixel);

struct FSlateKawaseBlurUpsampleParameters
{
	float NearSampleWeight;
	float FarSampleWeight;
	float NearSampleOffset;
	float FarSampleOffset;
	FVector2f SideSampleOffsets;
};

struct FSlateKawaseBlurInternalConfiguration
{
	// The number of downsample & upsample stages.
	uint32 NumDownsampleLevels;
	// The number of same-size Kawase passes at the lowest downsample level.
	uint32 LowestLevelSteps;
	// The sample offset (in source pixels) for downsample passes. Also used for the first same-size pass if NumDownsampleLevels == 0 so that it can be different from the second pass.
	float DownsampleOffset;
	// The sample offset for same-size Kawase passes at the lowest downsample level.
	float ResampleOffset;
	// Parameters for upsample passes.
	FSlateKawaseBlurUpsampleParameters UpsampleParameters;
};

FSlateKawaseBlurUpsampleParameters GetSlateKawaseBlurUpsampleParameters(float Sigma)
{
	if (Sigma < 1.f) // Upsample pass is only done when Sigma > 1.25
	{
		return FSlateKawaseBlurUpsampleParameters();
	}
	// Function approximation from optimized datapoints - all coefficients algorithmically generated
	const float X = Sigma;
	const float X2 = X*X;
	FSlateKawaseBlurUpsampleParameters Parameters;
	if (Sigma >= 1.543f)
	{
		Parameters.NearSampleWeight = 0.258865f + 0.804972f * FMath::Exp(-0.035687f*X2 - 0.949113f*X + 0.065214f);
		Parameters.FarSampleWeight = 0.234567f - 5.067121f * FMath::Exp(-0.194387f*X2 - 0.205952f*X - 2.948161f);
		Parameters.NearSampleOffset = 0.908440f + 4.887250f/(-3.585551f*X2 + 3.686305f*X - 6.595607f);
		Parameters.SideSampleOffsets.X = 0.901689f + 1.158662f/(-1.046629f*X2 + 1.466162f*X - 2.044516f);
	}
	else
	{
		Parameters.NearSampleWeight = 0.975216f - 0.713882f * FMath::Sqrt(-0.250094f*X2 + 1.061462f*X - 0.483218f);
		Parameters.FarSampleWeight = -0.049043f*X2 + 0.222989f*X - 0.114601f;
		Parameters.NearSampleOffset = X > 1.25f ? FMath::Max(0.171405f + 0.268551f * FMath::Sqrt(3.329612f*X2 - 7.222064f*X + 3.883447f), 0.25f) : 0.25f;
		Parameters.SideSampleOffsets.X = FMath::Max(0.957531f - 2.539860f/(2.309942f*X2 - 2.981188f*X + 3.588718f), 0.25f);
	}
	Parameters.SideSampleOffsets.Y = FMath::Min(-1.420319f - 1.375146f/(-0.831627f*X2 + 1.249141f*X - 1.997956f), -0.75f);
	Parameters.FarSampleOffset = FMath::Min(-1.408462f - 1.766000f/(-1.348784f*X2 + 2.441929f*X - 3.247581f), -0.75f);
	return Parameters;
}

static FVector2f GetSlateKawaseTwoFullResolutionPassesOffsets(float Sigma) {
	// Function approximation from optimized datapoints - all coefficients algorithmically generated
	const float X = Sigma;
	const float X2 = X*X;
	const float X3 = X*X2;
	const float SqrtX = FMath::Sqrt(X);
	FVector2f Offsets(0.f);
	if (X >= .9125f && X <= 1.18f) // Middle section
	{
		Offsets = FVector2f(.611335f - 1.199396f * FMath::Exp(1.f / (2.318341f*X3 - 5.224627f*X2 + 2.320031f*X + 4.521828f*SqrtX - 4.418420f)));
	}
	else if (X < 1.f)
	{
		if (X < .8f)
		{
			if (X >= .25f)
			{
				Offsets[0] = 2.581554f * FMath::Exp(1.f / (-.581899f*X2 - .030902f*X));
			}
			if (X >= .2f)
			{
				Offsets[1] = FMath::Max(-.005631f + .527485f * FMath::Exp(1.f / (-8.671486f*X3 - 6.569889f*X2 + 9.311589f*X - 4.983829f*SqrtX + .479089f)), 1.f);
			}
		}
		else
		{
			Offsets[0] = 68.634628f*X3 - 162.504166f*X2 + 103.115616f*X + 47.546867f*SqrtX - 55.950523f;
			Offsets[1] = .433818f - 7.626031f * FMath::Exp(1.f - 1.f / (6.921899f*X3 - .834526f*X2 - 15.626254f*X + 3.757118f*SqrtX + 6.258511f));
		}
	}
	else
	{
		Offsets[0] = FMath::Min(.535894f - .009497f * FMath::Loge(FMath::Max(-3.618996f*X3 + 6.220135f*X2 + 3.839638f*X - 7.252954f, .000001f)), .594476f);
		Offsets[1] = 1.263563f + .098106f * FMath::Loge(1.174112f*X3 - 4.153324f*X2 + 4.932609f*X - 1.965301f);
	}
	return Offsets;
}

FSlateKawaseBlurInternalConfiguration GetSlateKawaseBlurInternalConfiguration(float Sigma)
{
	// Constants and coefficients found by fitting optimized datapoints
	constexpr float SIGMA_TO_LEVELS_LOG_BASE = 2.043f; // The number of downscale & upscale stages increases by one every time Sigma is multiplied by this value

	FSlateKawaseBlurInternalConfiguration Configuration = { };
	if (Sigma <= .27f) // No blur
	{
		return Configuration;
	}
	if (Sigma <= .8f) // Single pass at full size
	{
		const float X = Sigma;
		Configuration.LowestLevelSteps = 1;
		Configuration.DownsampleOffset = Configuration.ResampleOffset = 0.255305f * FMath::Exp(1.f - 1.f / (2.392349f*X*X*X + 3.736583f*X*X - 1.020735f*X + 0.123777f));
	}
	else if (Sigma < 4.f/3.f) // Two passes at full size
	{
		const FVector2f Offsets = GetSlateKawaseTwoFullResolutionPassesOffsets(Sigma);
		Configuration.LowestLevelSteps = 2;
		Configuration.DownsampleOffset = Offsets[0];
		Configuration.ResampleOffset = Offsets[1];
	}
	else
	{
		Configuration.NumDownsampleLevels = FMath::Max(int32((FMath::Loge(Sigma) - FMath::Loge(3.5f)) / FMath::Loge(SIGMA_TO_LEVELS_LOG_BASE) + 2.f), 1);
		Configuration.DownsampleOffset = 7.f/9.f; // This has been found to be very close to the optimal value for all remaining cases.

		const float StageSigma = Configuration.NumDownsampleLevels <= 1 ? Sigma : Sigma * FMath::Pow(SIGMA_TO_LEVELS_LOG_BASE, 1.f - float(Configuration.NumDownsampleLevels)) - 0.16f;
		float UpsampleSigma = StageSigma;
		if (StageSigma > 2.f) {
			UpsampleSigma = 2.f;
			Configuration.LowestLevelSteps = 1;
			float X = StageSigma;
			if (Configuration.NumDownsampleLevels > 1)
			{
				X = 1.16f * (X - SIGMA_TO_LEVELS_LOG_BASE) + SIGMA_TO_LEVELS_LOG_BASE;
			}
			Configuration.ResampleOffset = 1.664566f - FMath::Exp(-0.082114f*X*X - 0.387889f*X + 1.595579f);
			if (Configuration.ResampleOffset > Configuration.DownsampleOffset) {
				Configuration.LowestLevelSteps = 2;
				Configuration.ResampleOffset = Configuration.NumDownsampleLevels <= 1 ? .625f * (StageSigma - SIGMA_TO_LEVELS_LOG_BASE) : 2.f/3.f * (StageSigma - 2.f);
			}
		}
		Configuration.UpsampleParameters = GetSlateKawaseBlurUpsampleParameters(UpsampleSigma);
	}
	return Configuration;
}

static FScreenPassTexture AddSlateKawaseBlurSymmetricalPass(FRDGBuilder& GraphBuilder, const FScreenPassTexture& InputTexture, uint32 DownscaleFactor, float SampleOffset)
{
	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const FIntPoint OutputExtent = DownscaleFactor > 1 ? GetDownscaledExtent(InputTexture.ViewRect.Size(), DownscaleFactor) : InputTexture.ViewRect.Size();
	TShaderMapRef<FSlatePostProcessResample2x2PS> PixelShader(ShaderMap);
	const FScreenPassRenderTarget Output(
		GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(OutputExtent, InputTexture.Texture->Desc.Format, FClearValueBinding::None, GetSlateTransientRenderTargetFlags()), TEXT("PostBlurUI")),
		ERenderTargetLoadAction::ENoAction);
	
	const FScreenPassTextureViewport InputViewport(InputTexture);

	// This ensures that if input resolution is not divisible by the DownscaleFactor, we actually scale exactly DownscaleFactor x DownscaleFactor pixels into one and pad the last row and column rather than just fitting to the rounded dimensions.
	const FScreenPassTextureViewport ProportionalInputViewport(InputTexture.Texture, FIntRect(InputTexture.ViewRect.Min, InputTexture.ViewRect.Min + FIntPoint(DownscaleFactor) * OutputExtent));
	// Input parameters are still computed from actual InputViewport, otherwise pixels from outside the viewport get blended into the last row and column.
	const FScreenPassTextureViewportParameters InputParameters = GetScreenPassTextureViewportParameters(InputViewport);
	const FScreenPassTextureViewport OutputViewport(Output);

	FSlatePostProcessResample2x2PS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessResample2x2PS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	PassParameters->ElementTexture = InputTexture.Texture;
	PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	PassParameters->ShaderParams = SampleOffset * FVector4f(InputParameters.ExtentInverse.X, InputParameters.ExtentInverse.Y, 0.0f, 0.0f);
	PassParameters->UVBounds = FVector4f(InputParameters.UVViewportBilinearMin, InputParameters.UVViewportBilinearMax);

	AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("PostBlurUI"), GMaxRHIFeatureLevel, OutputViewport, ProportionalInputViewport, PixelShader, PassParameters);
	return Output;
}

static FScreenPassTexture AddSlateKawaseBlurUpsamplePass(FRDGBuilder& GraphBuilder, const FScreenPassTexture& InputTexture, const FIntPoint& OutputExtent, const FSlateKawaseBlurUpsampleParameters& Parameters)
{
	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FSlatePostProcessOptimizedKawaseUpsamplePS> PixelShader(ShaderMap);
	const FScreenPassRenderTarget Output(
		GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(OutputExtent, InputTexture.Texture->Desc.Format, FClearValueBinding::None, GetSlateTransientRenderTargetFlags()), TEXT("PostBlurUI")),
		ERenderTargetLoadAction::ENoAction);
	
	const FScreenPassTextureViewport InputViewport(InputTexture);
	const FScreenPassTextureViewportParameters InputParameters = GetScreenPassTextureViewportParameters(InputViewport);
	const FScreenPassTextureViewport OutputViewport(Output.Texture, FIntRect(FIntPoint(0), FIntPoint(2) * InputTexture.ViewRect.Size()));

	FSlatePostProcessOptimizedKawaseUpsamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessOptimizedKawaseUpsamplePS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	PassParameters->ElementTexture = InputTexture.Texture;
	PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	PassParameters->ShaderParams = FVector4f(InputParameters.ExtentInverse.X, InputParameters.ExtentInverse.Y, Parameters.NearSampleWeight, Parameters.FarSampleWeight);
	PassParameters->ShaderParams2 = FVector4f(Parameters.SideSampleOffsets.X, Parameters.SideSampleOffsets.Y, Parameters.NearSampleOffset, Parameters.FarSampleOffset);
	PassParameters->UVBounds = FVector4f(InputParameters.UVViewportBilinearMin, InputParameters.UVViewportBilinearMax);

	AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("PostBlurUI"), GMaxRHIFeatureLevel, OutputViewport, InputViewport, PixelShader, PassParameters);
	return Output;
}

FScreenPassTexture AddSlateKawaseBlur(FRDGBuilder& GraphBuilder, const FScreenPassTexture& InputTexture, const FSlateKawaseBlurInternalConfiguration& Configuration)
{
	if (Configuration.NumDownsampleLevels == 0 && Configuration.LowestLevelSteps == 0)
	{
		return InputTexture;
	}

	FScreenPassTexture BlurTexture(InputTexture);
	TArray<FIntPoint, TInlineAllocator<256>> UpsampleStageExtents;
	UpsampleStageExtents.SetNumUninitialized(Configuration.NumDownsampleLevels);
	// Downsample passes
	for (uint32 DownsampleStage = 0; DownsampleStage < Configuration.NumDownsampleLevels; ++DownsampleStage)
	{
		UpsampleStageExtents[DownsampleStage] = BlurTexture.ViewRect.Size();
		BlurTexture = AddSlateKawaseBlurSymmetricalPass(GraphBuilder, BlurTexture, 2, Configuration.DownsampleOffset);
	}
	// Lowest level same-size passes
	for (uint32 LowestLevelStep = 0; LowestLevelStep < Configuration.LowestLevelSteps; ++LowestLevelStep)
	{
		const float SampleOffset = Configuration.NumDownsampleLevels == 0 && LowestLevelStep == 0 ? Configuration.DownsampleOffset : Configuration.ResampleOffset;
		BlurTexture = AddSlateKawaseBlurSymmetricalPass(GraphBuilder, BlurTexture, 1, SampleOffset);
	}
	// Upsample passes
	for (int32 UpsampleStage = int32(Configuration.NumDownsampleLevels)-1; UpsampleStage >= 0; --UpsampleStage)
	{
		BlurTexture = AddSlateKawaseBlurUpsamplePass(GraphBuilder, BlurTexture, UpsampleStageExtents[UpsampleStage], Configuration.UpsampleParameters);
	}
	return BlurTexture;
}

//////////////////////////////////////////////////////////////////////////

class FSlatePostProcessBlurPS : public FGlobalShader
{
public:
	static const int32 MAX_BLUR_SAMPLES = 127 / 2;

	DECLARE_GLOBAL_SHADER(FSlatePostProcessBlurPS);
	SHADER_USE_PARAMETER_STRUCT(FSlatePostProcessBlurPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ElementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ElementTextureSampler)
		SHADER_PARAMETER_ARRAY(FVector4f, WeightAndOffsets, [MAX_BLUR_SAMPLES])
		SHADER_PARAMETER(uint32, SampleCount)
		SHADER_PARAMETER(FVector4f, BufferSizeAndDirection)
		SHADER_PARAMETER(FVector4f, UVBounds)
		SHADER_PARAMETER(uint32, bKeepAlpha)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FSlatePostProcessBlurPS, "/Engine/Private/SlatePostProcessPixelShader.usf", "GaussianBlurMain", SF_Pixel);

FScreenPassTexture AddSlatePostProcessOldGaussianBlur(FRDGBuilder& GraphBuilder, const FSlatePostProcessBlurPassInputs& Inputs)
{
	const auto GetWeight = [](float Dist, float Strength)
	{
		float Strength2 = Strength*Strength;
		return (1.0f / FMath::Sqrt(2 * PI*Strength2))*FMath::Exp(-(Dist*Dist) / (2 * Strength2));
	};

	const auto GetWeightsAndOffset = [GetWeight](float Dist, float Sigma)
	{
		float Offset1 = Dist;
		float Weight1 = GetWeight(Offset1, Sigma);

		float Offset2 = Dist + 1;
		float Weight2 = GetWeight(Offset2, Sigma);

		float TotalWeight = Weight1 + Weight2;
		float Offset = 0;

		if (TotalWeight > 0)
		{
			Offset = (Weight1 * Offset1 + Weight2 * Offset2) / TotalWeight;
		}

		return FVector2f(TotalWeight, Offset);
	};

	// The kernel must be odd (the loop below writes one entry past the array for even sizes) and must fit in WeightAndOffsets,
	// which holds 4 samples per entry. SBackgroundBlur can request up to 255 (or more via Slate.BackgroundBlurMaxKernelSize).
	const uint32 MaxKernelSize = uint32(FSlatePostProcessBlurPS::MAX_BLUR_SAMPLES) * 4u - 1u;
	uint32 KernelSize = FMath::Clamp(Inputs.KernelSize, 1u, MaxKernelSize);
	if (KernelSize % 2u == 0u)
	{
		--KernelSize;
	}

	const int32 SampleCount = FMath::DivideAndRoundUp(KernelSize, 2u);

	// We need half of the sample count array because we're packing two samples into one float;
	TArray<FVector4f, FRDGArrayAllocator> WeightsAndOffsets;
	WeightsAndOffsets.AddUninitialized(SampleCount % 2 == 0 ? SampleCount / 2 : SampleCount / 2 + 1);
	WeightsAndOffsets[0] = FVector4f(FVector2f(GetWeight(0, Inputs.Strength), 0), GetWeightsAndOffset(1, Inputs.Strength) );

	for (uint32 X = 3, SampleIndex = 1; X < KernelSize; X += 4, SampleIndex++)
	{
		WeightsAndOffsets[SampleIndex] = FVector4f(GetWeightsAndOffset((float)X, Inputs.Strength), GetWeightsAndOffset((float)(X + 2), Inputs.Strength));
	}

	// Clamping the kernel drops its outermost samples, and the shader does not normalize the weights.
	// Scale the kept weights to the total weight of the requested kernel so an oversized blur is not darker than requested.
	// An even size samples the same SampleCount as the odd size below it, so rounding it down drops nothing and is not compensated.
	const uint32 RequestedKernelSize = Inputs.KernelSize % 2u == 0u && Inputs.KernelSize > 0u ? Inputs.KernelSize - 1u : Inputs.KernelSize;
	if (KernelSize != RequestedKernelSize)
	{
		const auto GetKernelTotalWeight = [&GetWeight, &GetWeightsAndOffset, KernelSize, Strength = Inputs.Strength](uint32 InKernelSize)
		{
			// Same samples as the array above: the center, then pairs on both sides of it.
			// Weights more than 8 sigma from the center are below 1e-13 of the peak, so samples past that distance are not summed:
			// the cost stays bounded by the blur strength even when Slate.BackgroundBlurMaxKernelSize allows huge requested kernels.
			const uint32 SummedKernelSize =
				FMath::Min(InKernelSize, FMath::Max(KernelSize, uint32(FMath::CeilToInt(8.0f * FMath::Abs(Strength))) + 4u));
			float TotalWeight = GetWeight(0, Strength) + 2.0f * GetWeightsAndOffset(1, Strength).X;
			for (uint32 X = 3; X < SummedKernelSize; X += 4)
			{
				TotalWeight += 2.0f * (GetWeightsAndOffset((float)X, Strength).X + GetWeightsAndOffset((float)(X + 2), Strength).X);
			}
			return TotalWeight;
		};

		const float KeptTotalWeight = GetKernelTotalWeight(KernelSize);
		if (KeptTotalWeight > 0.0f)
		{
			const float WeightScale = GetKernelTotalWeight(RequestedKernelSize) / KeptTotalWeight;
			for (FVector4f& WeightAndOffset : WeightsAndOffsets)
			{
				WeightAndOffset.X *= WeightScale;
				WeightAndOffset.Z *= WeightScale;
			}
		}
	}

	FScreenPassTextureViewport OutputTextureViewport(Inputs.InputRect.Size());

	const EPixelFormat InputPixelFormat = Inputs.InputTexture->Desc.Format;

	// Defaults to the input UI texture unless a downsample / composite pass is needed.
	FScreenPassTexture BlurInputTexture(Inputs.InputTexture, Inputs.InputRect);

	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	TShaderMapRef<FSlatePostProcessBlurPS> PixelShader(ShaderMap);

	FScreenPassRenderTarget BlurOutputTexture(
		GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(OutputTextureViewport.Extent, InputPixelFormat, FClearValueBinding::None, GetSlateTransientRenderTargetFlags()), TEXT("SlateBlurHorizontalTexture")),
		ERenderTargetLoadAction::ENoAction);

	FSlatePostProcessBlurPS::FParameters* PassParameters = nullptr;

	{
		const FScreenPassTextureViewport BlurInputViewport(BlurInputTexture);
		const FScreenPassTextureViewportParameters BlurInputParameters = GetScreenPassTextureViewportParameters(BlurInputViewport);

		PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessBlurPS::FParameters>();
		PassParameters->RenderTargets[0] = BlurOutputTexture.GetRenderTargetBinding();
		PassParameters->ElementTexture = BlurInputTexture.Texture;
		PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->SampleCount = SampleCount;
		PassParameters->BufferSizeAndDirection = FVector4f(BlurInputParameters.ExtentInverse, FVector2f(1.0f, 0.0f));
		PassParameters->UVBounds = FVector4f(BlurInputParameters.UVViewportBilinearMin, BlurInputParameters.UVViewportBilinearMax);
		PassParameters->bKeepAlpha = Inputs.bSceneIsSDR;

		check(PassParameters->WeightAndOffsets.Num() * sizeof(PassParameters->WeightAndOffsets[0]) >= WeightsAndOffsets.Num() * sizeof(WeightsAndOffsets[0]));
		FPlatformMemory::Memcpy(PassParameters->WeightAndOffsets.GetData(), WeightsAndOffsets.GetData(), WeightsAndOffsets.Num() * sizeof(WeightsAndOffsets[0]));

		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("Horizontal"), FeatureLevel, FScreenPassTextureViewport(BlurOutputTexture), BlurInputViewport, PixelShader, PassParameters);
	}

	BlurInputTexture = BlurOutputTexture;
	BlurOutputTexture = FScreenPassRenderTarget(
		GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(OutputTextureViewport.Extent, InputPixelFormat, FClearValueBinding::None, GetSlateTransientRenderTargetFlags()), TEXT("SlateBlurVerticalTexture")),
		ERenderTargetLoadAction::ENoAction);

	{
		const FScreenPassTextureViewport BlurInputViewport(BlurInputTexture);
		const FScreenPassTextureViewportParameters BlurInputParameters = GetScreenPassTextureViewportParameters(BlurInputViewport);

		PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessBlurPS::FParameters>();
		PassParameters->RenderTargets[0] = BlurOutputTexture.GetRenderTargetBinding();
		PassParameters->ElementTexture = BlurInputTexture.Texture;
		PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->SampleCount = SampleCount;
		PassParameters->BufferSizeAndDirection = FVector4f(BlurInputParameters.ExtentInverse, FVector2f(0.0f, 1.0f));
		PassParameters->UVBounds = FVector4f(BlurInputParameters.UVViewportBilinearMin, BlurInputParameters.UVViewportBilinearMax);
		PassParameters->bKeepAlpha = Inputs.bSceneIsSDR;

		check(PassParameters->WeightAndOffsets.Num() * sizeof(PassParameters->WeightAndOffsets[0]) >= WeightsAndOffsets.Num() * sizeof(WeightsAndOffsets[0]));
		FPlatformMemory::Memcpy(PassParameters->WeightAndOffsets.GetData(), WeightsAndOffsets.GetData(), WeightsAndOffsets.Num() * sizeof(WeightsAndOffsets[0]));

		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("Vertical"), FeatureLevel, FScreenPassTextureViewport(BlurOutputTexture), BlurInputViewport, PixelShader, PassParameters);
	}

	return BlurOutputTexture;
}

void AddSlatePostProcessBlurPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessBlurPassInputs& Inputs)
{
	if (!Inputs.OutputRect.Intersect(FIntRect(FIntPoint::ZeroValue, Inputs.OutputTexture->Desc.Extent)))
	{
		return;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "GaussianBlur");
	CSV_CUSTOM_STAT(Slate, PostProcessBlurPassCount, 1, ECsvCustomStatOp::Accumulate);

	FIntRect UnscaledRect(Inputs.OutputRect);
	FScreenPassTexture BlurInputTexture(Inputs.InputTexture, Inputs.InputRect);
	FScreenPassTexture BlurOutputTexture;
	FScreenPassTexture UnblurredComposite;
	FScreenPassTextureViewport OutputTextureViewport(Inputs.InputRect.Size());
	if (Inputs.DownsampleAmount > 1)
	{
		OutputTextureViewport = FScreenPassTextureViewport(GetDownscaledExtent(Inputs.InputRect.Size(), Inputs.DownsampleAmount));
	}

	// An SDR composite keeps the input resolution and is downsampled below, like directly drawn UI.
	// It includes the pixels the downsample pads the rect with.
	FIntRect CompositeRect = Inputs.InputRect;
	if (Inputs.DownsampleAmount > 1)
	{
		CompositeRect.Max = CompositeRect.Min + OutputTextureViewport.Extent * (int32)Inputs.DownsampleAmount;
	}

	FIntRect VisibleCompositeRect = CompositeRect;
	VisibleCompositeRect.Clip(FIntRect(FIntPoint::ZeroValue, Inputs.InputTexture->Desc.Extent));
	// IsEmpty() misses 0 x N and N x 0 rectangles, which have no pixels to composite.
	const bool bUnscaledComposite = Inputs.bSceneIsSDR && VisibleCompositeRect.Width() > 0 && VisibleCompositeRect.Height() > 0;

	// Need to composite the HDR scene texture with a separate SDR UI texture (which also does a downsample).
	if (Inputs.SDRCompositeUITexture)
	{
		FSlateCompositeHDRForBlurPassInputs CompositeInputs;
		CompositeInputs.InputRect = Inputs.InputRect;
		CompositeInputs.InputTexture = Inputs.InputTexture;
		CompositeInputs.InputCompositeTexture = Inputs.SDRCompositeUITexture;
		CompositeInputs.OutputExtent = OutputTextureViewport.Extent;
		CompositeInputs.HDRPaperWhiteInNits = Inputs.HDRPaperWhiteInNits;
		CompositeInputs.HDRMaximumLuminanceInNits = Inputs.HDRMaximumLuminanceInNits;
		// Preserving the composite UI texture implies capture into a post buffer, which is sampled with sRGB gamma; the normal blur path stays in linear HDR.
		CompositeInputs.bSRGBGamma = !Inputs.bClearCompositeUITexture;
		CompositeInputs.bSceneIsSDR = Inputs.bSceneIsSDR;

		if (bUnscaledComposite && VisibleCompositeRect != CompositeRect)
		{
			// A rect reaching outside the scene keeps the scene's extent, so it reads the same edge texels there as the scene itself would.
			FRDGTexture* CompositeTexture = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(Inputs.InputTexture->Desc.Extent, Inputs.InputTexture->Desc.Format, FClearValueBinding::Black, GetSlateTransientRenderTargetFlags()),
				TEXT("CompositeHDRUI"));

			CompositeInputs.InputRect = VisibleCompositeRect;
			CompositeInputs.Output = FScreenPassTexture(CompositeTexture, VisibleCompositeRect);
			CompositeInputs.OutputLoadAction = ERenderTargetLoadAction::ENoAction;

			AddSlateCompositeHDRForBlurPass(GraphBuilder, CompositeInputs);
			BlurInputTexture = FScreenPassTexture(CompositeTexture, Inputs.InputRect);
		}
		else if (bUnscaledComposite)
		{
			CompositeInputs.InputRect = CompositeRect;
			CompositeInputs.OutputExtent = CompositeRect.Size();

			const FScreenPassTexture Composite = AddSlateCompositeHDRForBlurPass(GraphBuilder, CompositeInputs);
			BlurInputTexture = FScreenPassTexture(Composite.Texture, FIntRect(FIntPoint::ZeroValue, Inputs.InputRect.Size()));
		}
		else
		{
			BlurInputTexture = AddSlateCompositeHDRForBlurPass(GraphBuilder, CompositeInputs);
		}

		if (Inputs.bSceneIsSDR)
		{
			UnblurredComposite = BlurInputTexture;
		}
	}

	// Need to do an explicit downsample pass.
	if (Inputs.DownsampleAmount > 1 && (!Inputs.SDRCompositeUITexture || bUnscaledComposite))
	{
		FSlatePostProcessDownsamplePassInputs DownsampleInputs;
		DownsampleInputs.InputTexture = BlurInputTexture;
		DownsampleInputs.OutputExtent = OutputTextureViewport.Extent;
		DownsampleInputs.Downscale = Inputs.DownsampleAmount;

		BlurInputTexture = AddSlatePostProcessDownsamplePass(GraphBuilder, DownsampleInputs);

		// If InputRect dimensions are not divisible by DownsampleAmount, this fixes up the subpixel alignment, since AddSlatePostProcessDownsamplePass rounds up the input extent.
		// For example if input width is 9 and downscale is 2x, the downsample pass actually takes 10 and shrinks to 5. Therefore, we need to upscale back to 10 and not 9 pixels.
		const FIntPoint UnscaledSize = FIntPoint(Inputs.DownsampleAmount) * BlurInputTexture.ViewRect.Size();
		if (Inputs.InputRect.Size() == Inputs.OutputRect.Size())
		{
			UnscaledRect.Max = UnscaledRect.Min + UnscaledSize;
		}
		else if (Inputs.InputRect.Width() != 0 && Inputs.InputRect.Height() != 0)
		{
			UnscaledRect.Max = UnscaledRect.Min + (FVector2f(Inputs.OutputRect.Size()) / FVector2f(Inputs.InputRect.Size()) * FVector2f(UnscaledSize)).IntPoint();
		}
	}

	if (SlatePostBlurDualKawaseFilterEnable)
	{
		const FSlateKawaseBlurInternalConfiguration Configuration = GetSlateKawaseBlurInternalConfiguration(Inputs.Strength);
		BlurOutputTexture = AddSlateKawaseBlur(GraphBuilder, BlurInputTexture, Configuration);
	}
	else
	{
		FSlatePostProcessBlurPassInputs DownscaledInputs(Inputs);
		DownscaledInputs.InputTexture = BlurInputTexture.Texture;
		DownscaledInputs.InputRect = BlurInputTexture.ViewRect;
		DownscaledInputs.DownsampleAmount = 0;
		BlurOutputTexture = AddSlatePostProcessOldGaussianBlur(GraphBuilder, DownscaledInputs);
	}

	FSlatePostProcessUpsampleInputs UpsampleInputs;
	UpsampleInputs.InputTexture = BlurOutputTexture;
	UpsampleInputs.OutputTextureToClear = (Inputs.SDRCompositeUITexture && Inputs.bClearCompositeUITexture) ? Inputs.SDRCompositeUITexture : nullptr;
	UpsampleInputs.OutputTexture = Inputs.OutputTexture;
	UpsampleInputs.OutputRect = UnscaledRect;
	UpsampleInputs.ClippingOp = Inputs.ClippingOp;
	UpsampleInputs.ClippingStencilBinding = Inputs.ClippingStencilBinding;
	UpsampleInputs.ClippingElementsViewRect = Inputs.ClippingElementsViewRect;
	UpsampleInputs.CornerRadius = Inputs.CornerRadius;
	UpsampleInputs.bSceneIsSDR = Inputs.bSceneIsSDR;
	UpsampleInputs.UnblurredComposite = UnblurredComposite;

	AddSlatePostProcessUpsamplePass(GraphBuilder, UpsampleInputs);
}

FRDGTexture* AddSlateSceneTintComposePass(FRDGBuilder& GraphBuilder, const FSlateSceneTintComposeInputs& Inputs)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	FRDGTexture* UIWriteMaskTexture = nullptr;
	if (RHISupportsRenderTargetWriteMask(GMaxRHIShaderPlatform))
	{
		FRenderTargetWriteMask::Decode(GraphBuilder, ShaderMap, MakeArrayView({ Inputs.ElementsTexture }), UIWriteMaskTexture, TexCreate_None, TEXT("UIRTWriteMask"));
	}

	// UnionRect-sized, at origin: the material tints and the write-back address it by Rect - UnionRect.Min.
	const EPixelFormat ComposeFormat = Inputs.bSceneIsSDR ? Inputs.SceneTexture->Desc.Format : PF_FloatR11G11B10;
	FRDGTexture* ComposeTexture = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Inputs.UnionRect.Size(), ComposeFormat, FClearValueBinding::Black, GetSlateTransientRenderTargetFlags()),
		TEXT("SlateSceneTintCompose"));

	FCompositeHDRForBlurPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FCompositeHDRForBlurPS::FUseSRGBEncoding>(!Inputs.bSceneIsSDR && Inputs.SceneTexture->Desc.Format == PF_FloatRGBA);
	PermutationVector.Set<FCompositeHDRForBlurPS::FSDRScene>(Inputs.bSceneIsSDR);

	FCompositeHDRForBlurPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositeHDRForBlurPS::FParameters>();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(ComposeTexture, ERenderTargetLoadAction::ENoAction);
	PassParameters->SceneTexture = Inputs.SceneTexture;
	PassParameters->UITexture = Inputs.ElementsTexture;
	PassParameters->UIWriteMaskTexture = UIWriteMaskTexture;
	PassParameters->UISampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	PassParameters->UITextureSize = Inputs.ElementsTexture->Desc.Extent;
	PassParameters->UILevel = GetSlateHDRUILevel();
	static const IConsoleVariable* const CVarHDRDisplayOverrideOSMaxLuminance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.Display.OverrideOSMaxLuminance"));
	const float MaxLuminance = CVarHDRDisplayOverrideOSMaxLuminance->GetBool()
		? HDRGetDisplayMaximumLuminance()
		: Inputs.HDRMaximumLuminanceInNits;
	PassParameters->UILuminance = GetSlateHDRCompositeUILuminance(Inputs.HDRPaperWhiteInNits, MaxLuminance);
	PassParameters->UICompositeEOTF = GetSlateHDRUICompositeEOTF();
	PassParameters->UICompositeEOTFGamma = GetSlateHDRUICompositeEOTFGamma();
	PassParameters->UICompositeBlend = GetSlateHDRUICompositeBlend();
	const float UICompositeBlendGamma = GetSlateHDRUICompositeBlendGamma();
	PassParameters->UICompositeBlendGamma = UICompositeBlendGamma;
	PassParameters->UICompositeBlendInvGamma = 1.f / UICompositeBlendGamma;

	TShaderMapRef<FScreenPassVS> VertexShader(ShaderMap);
	TShaderMapRef<FCompositeHDRForBlurPS> PixelShader(ShaderMap, PermutationVector);
	const FScreenPassPipelineState PipelineState(VertexShader, PixelShader);

	const TArrayView<FIntRect> Rects = GraphBuilder.AllocPODArrayView<FIntRect>(Inputs.Regions.Num());
	for (int32 RegionIndex = 0; RegionIndex < Inputs.Regions.Num(); ++RegionIndex)
	{
		Rects[RegionIndex] = Inputs.Regions[RegionIndex].Rect;
	}

	GraphBuilder.AddPass(RDG_EVENT_NAME("SlateSceneTintCompose"), PassParameters, ERDGPassFlags::Raster,
		[PassParameters, PipelineState, PixelShader, Rects, ElementsTexture = Inputs.ElementsTexture, ComposeTexture, UnionMin = Inputs.UnionRect.Min](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		SetScreenPassPipelineState(RHICmdList, PipelineState);
		SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);

		for (const FIntRect& Rect : Rects)
		{
			const FScreenPassTextureViewport InputViewport(ElementsTexture, Rect);
			const FScreenPassTextureViewport OutputViewport(ComposeTexture, FIntRect(Rect.Min - UnionMin, Rect.Max - UnionMin));
			RHICmdList.SetViewport(OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, 0.0f, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y, 1.0f);
			RHICmdList.SetScissorRect(true, OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y);
			DrawScreenPass_PostSetup(RHICmdList, FScreenPassViewInfo(), OutputViewport, InputViewport, PipelineState, EScreenPassDrawFlags::None);
		}
	});

	return ComposeTexture;
}

void AddSlateSceneTintWriteBackPass(FRDGBuilder& GraphBuilder, const FSlateSceneTintWriteBackInputs& Inputs)
{
	// Reuse the blur upsample shader: it combines the composited scene+UI base with the material tint (in the composite's
	// blend space), re-encodes into the scene's display format (RT0), and punches the region out of the UI texture (RT1).
	// No corner radius means a full overwrite / full punch of each region.
	FSlatePostProcessUpsamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessUpsamplePS::FParameters>();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(Inputs.OutputTexture, ERenderTargetLoadAction::ELoad);
	PassParameters->RenderTargets[1] = FRenderTargetBinding(Inputs.ElementsTexture, ERenderTargetLoadAction::ELoad);

	bool bAnyStencilClipping = false;
	for (const FSlateSceneTintRegion& Region : Inputs.Regions)
	{
		bAnyStencilClipping |= Region.ClippingOp && Region.ClippingOp->Method == EClippingMethod::Stencil;
	}
	// Without the binding, stencil-clipped regions fall back to their rects.
	const bool bStencilBound = bAnyStencilClipping && Inputs.ClippingStencilBinding != nullptr;
	if (bStencilBound)
	{
		PassParameters->RenderTargets.DepthStencil = *Inputs.ClippingStencilBinding;
	}

	const ESlatePostProcessUpsampleOutputFormat OutputFormat = GetSlateSceneWriteBackOutputFormat(Inputs.OutputTexture, Inputs.bSceneIsSDR);

	FSlatePostProcessUpsamplePS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FSlatePostProcessUpsamplePS::FUpsampleOutputFormat>(OutputFormat);
	PermutationVector.Set<FSlatePostProcessUpsamplePS::FSceneTintBlend>(Inputs.BlendMode);

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	TShaderMapRef<FScreenPassVS> VertexShader(ShaderMap);
	TShaderMapRef<FSlatePostProcessUpsamplePS> PixelShader(ShaderMap, PermutationVector);

	// Every region maps 1:1 onto the scene, so point sampling is exact. The rounded-box viewport params only feed the
	// (zero) corner radius and can describe the whole intermediate.
	const FScreenPassTextureViewportParameters IntermediateParameters = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.IntermediateTexture));
	PassParameters->ElementTexture = Inputs.IntermediateTexture;
	PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->ShaderParams = FVector4f(IntermediateParameters.ViewportSize, IntermediateParameters.UVViewportSize);
	PassParameters->ShaderParams2 = FVector4f::Zero();
	PassParameters->UpsampleUVViewportMin = IntermediateParameters.UVViewportMin;
	PassParameters->SceneTintTexture = Inputs.TintTexture;
	PassParameters->SceneTintTextureSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->UICompositeEOTF = GetSlateHDRUICompositeEOTF();
	PassParameters->UICompositeEOTFGamma = GetSlateHDRUICompositeEOTFGamma();
	PassParameters->UICompositeBlend = GetSlateHDRUICompositeBlend();
	const float UICompositeBlendGamma = GetSlateHDRUICompositeBlendGamma();
	PassParameters->UICompositeBlendGamma = UICompositeBlendGamma;
	PassParameters->UICompositeBlendInvGamma = 1.f / UICompositeBlendGamma;
	PassParameters->bSceneTintIsCoverage = Inputs.bTintIsCoverage;
	// Match the UI luminance the compose used to scale the UI, so the additive tint reconciles against the same reference.
	static const IConsoleVariable* const CVarHDRDisplayOverrideOSMaxLuminance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.Display.OverrideOSMaxLuminance"));
	const float MaxLuminance = CVarHDRDisplayOverrideOSMaxLuminance->GetBool()
		? HDRGetDisplayMaximumLuminance()
		: Inputs.HDRMaximumLuminanceInNits;
	PassParameters->UILuminance = GetSlateHDRCompositeUILuminance(Inputs.HDRPaperWhiteInNits, MaxLuminance);
	PassParameters->MaxLuminanceOver80 = MaxLuminance / UE_SCRGB_WHITE_NITS;

	// RT0: overwrite. RT1: punch the region out of the UI texture.
	FRHIBlendState* BlendState = TStaticBlendState<
		CW_RGBA, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_RGBA, BO_Add, BF_Zero, BF_Zero, BO_Add, BF_Zero, BF_Zero>::GetRHI();
	const FScreenPassPipelineState PipelineState(VertexShader, PixelShader, BlendState);

	const TArrayView<FSlateSceneTintRegion> Regions = GraphBuilder.AllocPODArrayView<FSlateSceneTintRegion>(Inputs.Regions.Num());
	for (int32 RegionIndex = 0; RegionIndex < Inputs.Regions.Num(); ++RegionIndex)
	{
		Regions[RegionIndex] = Inputs.Regions[RegionIndex];
	}

	GraphBuilder.AddPass(RDG_EVENT_NAME("SlateSceneTintWriteBack"), PassParameters, ERDGPassFlags::Raster,
		[PassParameters, PipelineState, PixelShader, Regions, bStencilBound, PreservedStencilOp = Inputs.PreservedStencilOp, IntermediateTexture = Inputs.IntermediateTexture, OutputTexture = Inputs.OutputTexture, UnionMin = Inputs.UnionRect.Min, ClippingElementsViewRect = Inputs.ClippingElementsViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
	{
		// Reuse the last stencil mask; rebuilding it can admit pixels outside the clip.
		const FSlateClippingOp* LastStencilOp = bStencilBound ? PreservedStencilOp : nullptr;

		for (const FSlateSceneTintRegion& Region : Regions)
		{
			const bool bStencilClipped = Region.ClippingOp && Region.ClippingOp->Method == EClippingMethod::Stencil;
			const FSlateClippingOp* ClippingOp = bStencilClipped && !bStencilBound ? nullptr : Region.ClippingOp;

			FScreenPassPipelineState RegionPipelineState = PipelineState;
			GetSlateClippingPipelineState(ClippingOp, RegionPipelineState.DepthStencilState, RegionPipelineState.StencilRef);

			if (ClippingOp && ClippingOp->Method == EClippingMethod::Stencil && ClippingOp != LastStencilOp)
			{
				// Stencil clipping quads have their own viewport and issue their own draw calls.
				RHICmdList.SetViewport(ClippingElementsViewRect.Min.X, ClippingElementsViewRect.Min.Y, 0.0f, ClippingElementsViewRect.Max.X, ClippingElementsViewRect.Max.Y, 1.0f);
				SetSlateClipping(RHICmdList, ClippingOp, ClippingElementsViewRect);
				LastStencilOp = ClippingOp;
			}

			const FScreenPassTextureViewport OutputViewport(OutputTexture, Region.Rect);
			const FScreenPassTextureViewport InputViewport(IntermediateTexture, FIntRect(Region.Rect.Min - UnionMin, Region.Rect.Max - UnionMin));

			// Reset after stencil draws; constrain the oversized triangle to this region.
			RHICmdList.SetViewport(OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, 0.0f, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y, 1.0f);
			RHICmdList.SetScissorRect(true, OutputViewport.Rect.Min.X, OutputViewport.Rect.Min.Y, OutputViewport.Rect.Max.X, OutputViewport.Rect.Max.Y);

			if (ClippingOp && ClippingOp->Method == EClippingMethod::Scissor)
			{
				FIntRect ScissorBounds = ClippingElementsViewRect;
				ScissorBounds.Clip(OutputViewport.Rect);
				SetSlateClipping(RHICmdList, ClippingOp, ScissorBounds);
			}

			SetScreenPassPipelineState(RHICmdList, RegionPipelineState);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParameters);
			DrawScreenPass_PostSetup(RHICmdList, FScreenPassViewInfo(), OutputViewport, InputViewport, RegionPipelineState, EScreenPassDrawFlags::None);
		}
	});
}

void AddSlatePostProcessCopy(FRDGBuilder& GraphBuilder, FScreenPassTexture Input, FScreenPassTexture Output)
{
	if (Input.ViewRect.Size() == Output.ViewRect.Size())
	{
		AddDrawTexturePass(GraphBuilder, FScreenPassViewInfo(), Input, Output);
	}
	else
	{
		// Like AddDrawTexturePass but with SF_Bilinear

		const FScreenPassRenderTarget OutputTarget(Output, ERenderTargetLoadAction::ELoad);
		const FScreenPassTextureViewport InputViewport(Input);
		const FScreenPassTextureViewport OutputViewport(Output);

		TShaderMapRef<FCopyRectPS> PixelShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		FCopyRectPS::FParameters* Parameters = GraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
		Parameters->InputTexture = Input.Texture;
		Parameters->InputSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
		Parameters->RenderTargets[0] = OutputTarget.GetRenderTargetBinding();
		Parameters->RenderTargets.MultiViewCount = 1;

		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DrawTexture"), FScreenPassViewInfo(), OutputViewport, InputViewport, PixelShader, Parameters);
	}
}

void AddSlatePostProcessCopy(FRDGBuilder& GraphBuilder, const FSlatePostProcessSimpleCopyPassInputs& Inputs)
{
	// The scene and UI are separate, so composite them directly into the output (as SDR) instead of copying.
	if (Inputs.SDRCompositeUITexture)
	{
		FSlateCompositeHDRForBlurPassInputs CompositeInputs;
		CompositeInputs.InputRect = Inputs.InputTexture.ViewRect;
		CompositeInputs.InputTexture = Inputs.InputTexture.Texture;
		CompositeInputs.InputCompositeTexture = Inputs.SDRCompositeUITexture;
		CompositeInputs.OutputExtent = Inputs.OutputTexture.ViewRect.Size();
		CompositeInputs.HDRPaperWhiteInNits = Inputs.HDRPaperWhiteInNits;
		CompositeInputs.HDRMaximumLuminanceInNits = Inputs.HDRMaximumLuminanceInNits;
		CompositeInputs.bSRGBGamma = true;
		CompositeInputs.bSceneIsSDR = Inputs.bSceneIsSDR;
		CompositeInputs.Output = Inputs.OutputTexture;

		AddSlateCompositeHDRForBlurPass(GraphBuilder, CompositeInputs);
	}
	else
	{
		AddSlatePostProcessCopy(GraphBuilder, Inputs.InputTexture, Inputs.OutputTexture);
	}
}

void AddSlatePostProcessBlurPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessSimpleBlurPassInputs& SimpleInputs)
{
	const int32 MinKernelSize = 3;
	const int32 MaxKernelSize = 255;
	const int32 Downsample2Threshold = 9; // Reached at blur strength 3.166
	const int32 Downsample3Threshold = 64; // Reached at blur strength 21.166
	const int32 Downsample4Threshold = 96; // Reached at blur strength 31.833
	const float StrengthToKernelSize = 3.0f;
	const float MinStrength = 0.5f;

	float Strength = FMath::Max(MinStrength, SimpleInputs.Strength);
	if (SlatePostBlurStrengthOverride > 0.f)
	{
		Strength = FMath::Max(MinStrength, SlatePostBlurStrengthOverride);
	}
	int32 KernelSize = FMath::RoundToInt(Strength * StrengthToKernelSize);
	int32 DownsampleAmount = 0;

	if (KernelSize > Downsample2Threshold)
	{
		DownsampleAmount = KernelSize >= Downsample3Threshold ? KernelSize >= Downsample4Threshold ? 4 : 3 : 2;
		KernelSize /= DownsampleAmount;
	}

	// Kernel sizes must be odd
	if (KernelSize % 2 == 0)
	{
		++KernelSize;
	}

	if (DownsampleAmount > 0)
	{
		Strength /= DownsampleAmount;
	}

	KernelSize = FMath::Clamp(KernelSize, MinKernelSize, MaxKernelSize);

	FSlatePostProcessBlurPassInputs Inputs;
	Inputs.InputTexture     = SimpleInputs.InputTexture.Texture;
	Inputs.InputRect        = SimpleInputs.InputTexture.ViewRect;
	Inputs.OutputTexture    = SimpleInputs.OutputTexture.Texture;
	Inputs.OutputRect       = SimpleInputs.OutputTexture.ViewRect;
	Inputs.KernelSize       = KernelSize;
	Inputs.Strength         = Strength;
	Inputs.DownsampleAmount = DownsampleAmount;
	Inputs.SDRCompositeUITexture    = SimpleInputs.SDRCompositeUITexture;
	Inputs.HDRPaperWhiteInNits      = SimpleInputs.HDRPaperWhiteInNits;
	Inputs.bClearCompositeUITexture = false;
	Inputs.bSceneIsSDR              = SimpleInputs.bSceneIsSDR;

	AddSlatePostProcessBlurPass(GraphBuilder, Inputs);
}

//////////////////////////////////////////////////////////////////////////

class FSlatePostProcessColorDeficiencyPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSlatePostProcessColorDeficiencyPS);
	SHADER_USE_PARAMETER_STRUCT(FSlatePostProcessColorDeficiencyPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ElementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ElementTextureSampler)
		SHADER_PARAMETER(float, ColorVisionDeficiencyType)
		SHADER_PARAMETER(float, ColorVisionDeficiencySeverity)
		SHADER_PARAMETER(float, bCorrectDeficiency)
		SHADER_PARAMETER(float, bSimulateCorrectionWithDeficiency)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FSlatePostProcessColorDeficiencyPS, "/Engine/Private/SlatePostProcessColorDeficiencyPixelShader.usf", "ColorDeficiencyMain", SF_Pixel);

void AddSlatePostProcessColorDeficiencyPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessColorDeficiencyPassInputs& Inputs)
{
	const ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	TShaderMapRef<FSlatePostProcessColorDeficiencyPS> PixelShader(ShaderMap);
	const FRDGTextureDesc& InputDesc = Inputs.InputTexture.Texture->Desc;

	const FScreenPassRenderTarget Output(
		GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(InputDesc.Extent, InputDesc.Format, FClearValueBinding::None, GetSlateTransientRenderTargetFlags()), TEXT("ColorDeficiency")),
		ERenderTargetLoadAction::ENoAction);

	FSlatePostProcessColorDeficiencyPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FSlatePostProcessColorDeficiencyPS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	PassParameters->ElementTexture = Inputs.InputTexture.Texture;
	PassParameters->ElementTextureSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->ColorVisionDeficiencyType = (float)GSlateColorDeficiencyType;
	PassParameters->ColorVisionDeficiencySeverity = (float)GSlateColorDeficiencySeverity;
	PassParameters->bCorrectDeficiency = GSlateColorDeficiencyCorrection ? 1.0f : 0.0f;
	PassParameters->bSimulateCorrectionWithDeficiency = GSlateShowColorDeficiencyCorrectionWithDeficiency ? 1.0f : 0.0f;

	const FScreenPassTextureViewport Viewport(Output);
	AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("ColorDeficiency"), FeatureLevel, Viewport, Viewport, PixelShader, PassParameters);

	FSlatePostProcessUpsampleInputs UpsampleInputs;
	UpsampleInputs.InputTexture = Output;
	UpsampleInputs.OutputTexture = Inputs.OutputTexture.Texture;
	UpsampleInputs.OutputRect = Inputs.OutputTexture.ViewRect;

	AddSlatePostProcessUpsamplePass(GraphBuilder, UpsampleInputs);
}
