// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EOSOverlayHDRCompositor.h"
#include "EOSShared.h"

#if WITH_ENGINE

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HDRHelper.h"
#include "PixelShaderUtils.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "Widgets/SWindow.h"

static TAutoConsoleVariable<int32> CVarEOSOverlayHDRComposite(
	TEXT("eos.Overlay.HDRComposite"),
	1,
	TEXT("Controls how the EOS social overlay is drawn when the backbuffer is an HDR format.\n")
	TEXT("The EOS SDK draws the overlay as SDR (sRGB) content with no color-space awareness, which looks\n")
	TEXT("wrong when written straight into an HDR (PQ/scRGB) backbuffer.\n")
	TEXT("1: Draw the overlay into an SDR intermediate and composite it with correct sRGB->HDR encoding (default)\n")
	TEXT("0: Legacy path - let the SDK draw directly into the HDR backbuffer"),
	ECVF_RenderThreadSafe);

namespace
{
	float GetHDRCVarFloat(const IConsoleVariable* CVar, float Default)
	{
		return CVar ? CVar->GetFloat() : Default;
	}

	int32 GetHDRCVarInt(const IConsoleVariable* CVar, int32 Default)
	{
		return CVar ? CVar->GetInt() : Default;
	}

	bool GetHDRCVarBool(const IConsoleVariable* CVar, bool bDefault)
	{
		return CVar ? CVar->GetBool() : bDefault;
	}

	bool IsSCRGBFormat(EPixelFormat Format)
	{
		return Format == PF_FloatRGBA || Format == PF_A16B16G16R16;
	}

	bool UseComputeShader(ETextureCreateFlags Flags)
	{
		return EnumHasAnyFlags(Flags, ETextureCreateFlags::UAV);
	}

	bool IsHDRBackBufferFormat(EPixelFormat Format)
	{
		// HDR swapchains use a 10-bit PQ or a float scRGB format.
		return Format == PF_A2B10G10R10
			|| Format == PF_A2R10G10B10
			|| Format == PF_FloatRGBA
			|| Format == PF_A16B16G16R16
			|| Format == PF_FloatR11G11B10;
	}

	FEOSOverlayHDRDisplayInfo FetchEOSOverlayHDRDisplayInfo()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return {};
		}

		FVector2D WindowTopLeft = FVector2D::ZeroVector;
		FVector2D WindowBottomRight = FVector2D::ZeroVector;
		void* OSWindow = nullptr;
		if (const TSharedPtr<SWindow> ActiveWindow = FSlateApplication::Get().GetActiveTopLevelWindow())
		{
			WindowTopLeft = FVector2D(ActiveWindow->GetPositionInScreen());
			WindowBottomRight = WindowTopLeft + FVector2D(ActiveWindow->GetSizeInScreen());

			const TSharedPtr<FGenericWindow> NativeWindow = ActiveWindow->GetNativeWindow();
			OSWindow = NativeWindow.IsValid() ? NativeWindow->GetOSWindowHandle() : nullptr;
		}

		FHDRMetaData HDRMetaData;
		HDRGetMetaDataForWindow(HDRMetaData, WindowTopLeft, WindowBottomRight, OSWindow);

		return { HDRMetaData.HDRPaperWhiteInNits, HDRMetaData.MaximumLuminanceInNits };
	}
}

// Parameters shared by both the pixel (copy) and compute (in-place) composite paths.
BEGIN_SHADER_PARAMETER_STRUCT(FEOSOverlayCompositeParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SDRSourceTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, SDRSourceSampler)
	SHADER_PARAMETER(float, UILevel)
	SHADER_PARAMETER(float, UILuminance)
	SHADER_PARAMETER(float, MaxLuminance)
	SHADER_PARAMETER(int32, UICompositeEOTF)
	SHADER_PARAMETER(float, UICompositeEOTFGamma)
	SHADER_PARAMETER(int32, UICompositeBlend)
	SHADER_PARAMETER(float, UICompositeBlendGamma)
	SHADER_PARAMETER(float, UICompositeBlendInvGamma)
	SHADER_PARAMETER(FVector2f, RcpOutputExtent)
END_SHADER_PARAMETER_STRUCT()

/** Shared base for the composite shaders: the scRGB-vs-PQ permutation and feature-level gate. */
class FEOSOverlayCompositeShader : public FGlobalShader
{
public:
	class FSCRGBEncoding : SHADER_PERMUTATION_BOOL("SCRGB_ENCODING");
	using FPermutationDomain = TShaderPermutationDomain<FSCRGBEncoding>;

	FEOSOverlayCompositeShader() = default;
	FEOSOverlayCompositeShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

/** Pixel path: reads a copy of the backbuffer and writes the composited result. Used where the swapchain can't be a UAV (e.g. Switch2). */
class FEOSOverlayCompositePS : public FEOSOverlayCompositeShader
{
public:
	DECLARE_GLOBAL_SHADER(FEOSOverlayCompositePS);
	SHADER_USE_PARAMETER_STRUCT(FEOSOverlayCompositePS, FEOSOverlayCompositeShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FEOSOverlayCompositeParameters, Common)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, HDRTargetTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, HDRTargetSampler)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

/** Compute path: reads and writes the backbuffer in place via a UAV, avoiding the copy. Used where swapchain UAVs are supported */
class FEOSOverlayCompositeCS : public FEOSOverlayCompositeShader
{
public:
	DECLARE_GLOBAL_SHADER(FEOSOverlayCompositeCS);
	SHADER_USE_PARAMETER_STRUCT(FEOSOverlayCompositeCS, FEOSOverlayCompositeShader);

	static constexpr uint32 ThreadGroupSize = 8;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FEOSOverlayCompositeParameters, Common)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWHDRTarget)
		SHADER_PARAMETER(FIntPoint, OutputExtent)
	END_SHADER_PARAMETER_STRUCT()

	static bool IsSupported(EShaderPlatform Platform)
	{
		// Matches the engine's FCompositeCS gate: the swapchain must be bindable as a 4-component read/write UAV.
		return RHISupports4ComponentUAVReadWrite(Platform) && RHISupportsSwapchainUAVs(Platform);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return FEOSOverlayCompositeShader::ShouldCompilePermutation(Parameters) && IsSupported(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_COMPUTE_FOR_COMPOSITION"), 1);
		OutEnvironment.SetDefine(TEXT("NUM_THREADS_PER_GROUP"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FEOSOverlayCompositePS, "/Plugin/EOSShared/Private/EOSOverlayComposite.usf", "MainPS", SF_Pixel);
IMPLEMENT_GLOBAL_SHADER(FEOSOverlayCompositeCS, "/Plugin/EOSShared/Private/EOSOverlayComposite.usf", "MainCS", SF_Compute);

FEOSOverlayHDRCompositor::~FEOSOverlayHDRCompositor() = default;

bool FEOSOverlayHDRCompositor::ShouldComposite(const FRHITexture* BackBuffer)
{
	if (BackBuffer == nullptr || CVarEOSOverlayHDRComposite.GetValueOnRenderThread() == 0)
	{
		return false;
	}

	return IsHDRAllowed() && IsHDREnabled() && IsHDRBackBufferFormat(BackBuffer->GetDesc().Format);
}

FRHITexture* FEOSOverlayHDRCompositor::AcquireOverlayRenderTarget_RenderThread(FRHICommandListImmediate& RHICmdList, const FRHITexture* BackBuffer)
{
	check(IsInRenderingThread());

	if (BackBuffer == nullptr)
	{
		return nullptr;
	}

	const FIntPoint Size = BackBuffer->GetDesc().Extent;
	if (!OverlayRenderTarget.IsValid() || OverlayRenderTarget->GetDesc().Extent != Size)
	{
		if (!OverlayRenderTarget.IsValid())
		{
			UE_LOGF(LogEOSShared, Log, "Creating OverlayRenderTarget for HDR compositing (%s shader) with size=%dx%d format=%s",
				FEOSOverlayCompositeCS::IsSupported(GMaxRHIShaderPlatform) && UseComputeShader(BackBuffer->GetDesc().Flags) ? "compute" : "pixel",
				Size.X, Size.Y,
				IsSCRGBFormat(BackBuffer->GetDesc().Format) ? "scRGB" : "PQ");
		}
		else
		{
			UE_LOGF(LogEOSShared, Log, "Resizing OverlayRenderTarget to %dx%d", Size.X, Size.Y);
		}

		// Match the SDR (non-HDR) backbuffer format so the SDK draws exactly as it does on the known-good SDR path.
		const FRHITextureCreateDesc Desc =
			FRHITextureCreateDesc::Create2D(TEXT("EOSOverlaySDR"), Size, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource)
			.SetClearValue(FClearValueBinding::Transparent)
			.SetInitialState(ERHIAccess::RTV);

		OverlayRenderTarget = RHICmdList.CreateTexture(Desc);
	}

	// Clearing to transparent black means the SDK's standard alpha-over blend accumulates as premultiplied
	// alpha (out.rgb = src.rgb*src.a onto zero), which is the convention the composite shader un-premultiplies.
	RHICmdList.Transition(FRHITransitionInfo(OverlayRenderTarget, ERHIAccess::Unknown, ERHIAccess::RTV));
	FRHIRenderPassInfo RPInfo(OverlayRenderTarget, ERenderTargetActions::Clear_Store);
	RHICmdList.BeginRenderPass(RPInfo, TEXT("ClearEOSOverlayRT"));
	RHICmdList.EndRenderPass();

	return OverlayRenderTarget.GetReference();
}

void FEOSOverlayHDRCompositor::CompositeToBackBuffer_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* BackBuffer, const FEOSOverlayHDRDisplayInfo& DisplayInfo)
{
	check(IsInRenderingThread());

	if (!OverlayRenderTarget.IsValid() || BackBuffer == nullptr)
	{
		return;
	}

	FGlobalShaderMap* const ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	FRDGBuilder GraphBuilder(RHICmdList);

	FRDGTextureRef BackBufferTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(BackBuffer, TEXT("EOSHDRBackBuffer")));
	FRDGTextureRef OverlayTexture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(OverlayRenderTarget.GetReference(), TEXT("EOSOverlaySDR")));
	const FIntPoint OutputExtent = BackBufferTexture->Desc.Extent;

	// Source the same values Slate's own HDR UI compositor uses so the EOS overlay matches engine UI.
	static IConsoleVariable* const CVarUILevel = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.Level"));
	static IConsoleVariable* const CVarUILuminanceMode = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.Luminance.Mode"));
	static IConsoleVariable* const CVarUILuminance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.Luminance"));
	static IConsoleVariable* const CVarOverrideOSMaxLuminance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.Display.OverrideOSMaxLuminance"));
	static IConsoleVariable* const CVarUICompositeEOTF = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.CompositeEOTF"));
	static IConsoleVariable* const CVarUICompositeEOTFGamma = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.CompositeEOTF.Gamma"));
	static IConsoleVariable* const CVarUICompositeBlend = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.CompositeBlend"));
	static IConsoleVariable* const CVarUICompositeBlendGamma = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.CompositeBlend.Gamma"));

	// Paper white and peak luminance come from the display's HDR metadata first, with the cvars only used as override or fallback
	const float UILevel = GetHDRCVarFloat(CVarUILevel, 1.0f);
	const float UILuminance = GetHDRCVarInt(CVarUILuminanceMode, 0) != 0
		? GetHDRCVarFloat(CVarUILuminance, 203.0f)
		: DisplayInfo.PaperWhiteNits;
	float MaxLuminance = GetHDRCVarBool(CVarOverrideOSMaxLuminance, false)
		? HDRGetDisplayMaximumLuminance()
		: DisplayInfo.MaxLuminanceNits;
	if (MaxLuminance <= 0.0f)
	{
		MaxLuminance = 1000.0f;
	}
	float BlendGamma = GetHDRCVarFloat(CVarUICompositeBlendGamma, 2.4f);
	if (BlendGamma <= 0.0f)
	{
		BlendGamma = 2.4f;
	}

	FEOSOverlayCompositeParameters Common;
	Common.SDRSourceTexture = OverlayTexture;
	Common.SDRSourceSampler = TStaticSamplerState<SF_Point>::GetRHI();
	Common.UILevel = UILevel;
	Common.UILuminance = FMath::Min(UILuminance * UILevel, MaxLuminance);
	Common.MaxLuminance = MaxLuminance;
	Common.UICompositeEOTF = GetHDRCVarInt(CVarUICompositeEOTF, 0);
	Common.UICompositeEOTFGamma = GetHDRCVarFloat(CVarUICompositeEOTFGamma, 2.4f);
	Common.UICompositeBlend = GetHDRCVarInt(CVarUICompositeBlend, 0);
	Common.UICompositeBlendGamma = BlendGamma;
	Common.UICompositeBlendInvGamma = 1.0f / BlendGamma;
	Common.RcpOutputExtent = FVector2f(1.0f / OutputExtent.X, 1.0f / OutputExtent.Y);

	FEOSOverlayCompositeShader::FPermutationDomain PermutationVector;
	PermutationVector.Set<FEOSOverlayCompositeShader::FSCRGBEncoding>(IsSCRGBFormat(BackBuffer->GetDesc().Format));

	// Prefer the in-place compute path with a UAV backbuffer, as it avoids the full-screen copy
	if (FEOSOverlayCompositeCS::IsSupported(GMaxRHIShaderPlatform) && UseComputeShader(BackBufferTexture->Desc.Flags))
	{
		FEOSOverlayCompositeCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FEOSOverlayCompositeCS::FParameters>();
		PassParameters->Common = Common;
		PassParameters->RWHDRTarget = GraphBuilder.CreateUAV(BackBufferTexture);
		PassParameters->OutputExtent = OutputExtent;

		TShaderMapRef<FEOSOverlayCompositeCS> ComputeShader(ShaderMap, PermutationVector);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("EOSOverlayHDRComposite(CS)"),
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(OutputExtent, FEOSOverlayCompositeCS::ThreadGroupSize));
	}
	else
	{
		FRDGTextureRef HDRTargetCopy = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(OutputExtent, BackBufferTexture->Desc.Format, FClearValueBinding::Black, ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable),
			TEXT("EOSHDRTargetCopy"));
		AddCopyTexturePass(GraphBuilder, BackBufferTexture, HDRTargetCopy);

		FEOSOverlayCompositePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FEOSOverlayCompositePS::FParameters>();
		PassParameters->Common = Common;
		PassParameters->HDRTargetTexture = HDRTargetCopy;
		PassParameters->HDRTargetSampler = TStaticSamplerState<SF_Point>::GetRHI();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(BackBufferTexture, ERenderTargetLoadAction::ELoad);

		TShaderMapRef<FEOSOverlayCompositePS> PixelShader(ShaderMap, PermutationVector);
		FPixelShaderUtils::AddFullscreenPass(GraphBuilder, ShaderMap, RDG_EVENT_NAME("EOSOverlayHDRComposite(PS)"), PixelShader, PassParameters, FIntRect(FIntPoint::ZeroValue, OutputExtent));
	}

	// The backbuffer is presented immediately after this composite.
	GraphBuilder.SetTextureAccessFinal(BackBufferTexture, ERHIAccess::Present);
	GraphBuilder.Execute();
}

#endif // WITH_ENGINE

FEOSOverlayHDRDisplayInfo FEOSOverlayHDRDisplayInfo::Snapshot_GameThread()
{
#if WITH_ENGINE
	// Some platforms (ie. Switch2) retrieve HDR metadata through FSlateApplication, which is only allowed on the game thread.
	check(IsInGameThread());

	return FetchEOSOverlayHDRDisplayInfo();
#else
	return {};
#endif
}
