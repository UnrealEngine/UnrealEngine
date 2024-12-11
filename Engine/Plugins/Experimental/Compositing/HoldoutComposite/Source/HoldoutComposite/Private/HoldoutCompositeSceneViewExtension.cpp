// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutCompositeSceneViewExtension.h"

#include "HoldoutCompositeModule.h"
#include "HoldoutComposite.h"

#include "Components/PrimitiveComponent.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "EngineUtils.h"
#include "Engine/Texture.h"
#include "FXRenderingUtils.h"
#include "HDRHelper.h"
#include "Materials/Material.h"
#include "PixelShaderUtils.h"
#include "PostProcess/LensDistortion.h"
#include "PostProcess/PostProcessAA.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "Rendering/CustomRenderPass.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SystemTextures.h"
#include "TextureResource.h"

DECLARE_GPU_STAT_NAMED(FHoldoutCompositeDilate, TEXT("HoldoutComposite.Dilate"));
DECLARE_GPU_STAT_NAMED(FHoldoutCompositeGamma, TEXT("HoldoutComposite.Gamma"));
DECLARE_GPU_STAT_NAMED(FHoldoutCompositeSSRInput, TEXT("HoldoutComposite.SSRInput"));
DECLARE_GPU_STAT_NAMED(FHoldoutCompositeFinal, TEXT("HoldoutComposite.Final"));

namespace HoldoutComposite
{
	enum class ESourceEncoding : uint32
	{
		Linear = 0,
		Gamma = 1,
		sRGB = 2,
	};

	static constexpr float DefaultGamma = 2.2f;

	// Return the RDG texture from the the override texture uobject
	FRDGTextureRef GetTextureOverride_RenderThread(FRDGBuilder& GraphBuilder, const TWeakObjectPtr<UTexture> InTexture)
	{
		constexpr bool bEvenIfPendingKill = false;
		constexpr bool bThreadSafeTest = true;
		if (InTexture.IsValid(bEvenIfPendingKill, bThreadSafeTest))
		{
			if (FTextureResource* TextureResource = InTexture.GetEvenIfUnreachable()->GetResource())
			{
				const FTextureRHIRef& TextureRHI = TextureResource->GetTextureRHI();
				if (TextureRHI.IsValid())
				{
					FRDGTextureRef TextureRDG = GraphBuilder.FindExternalTexture(TextureRHI.GetReference());

					if (TextureRDG == nullptr)
					{
						TextureRDG = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TextureRHI.GetReference(), TEXT("CompositeTextureOverride")));
					}

					return TextureRDG;
				}
			}
		}

		return nullptr;
	}
}

class FHoldoutCompositeDilateShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHoldoutCompositeDilateShader);
	SHADER_USE_PARAMETER_STRUCT(FHoldoutCompositeDilateShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWOutputTexture)
		SHADER_PARAMETER(FIntPoint, Dimensions)
	END_SHADER_PARAMETER_STRUCT()

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("TILE_SIZE"), ThreadGroupSize);

		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}

	static const uint32 ThreadGroupSize = 16;
};
IMPLEMENT_GLOBAL_SHADER(FHoldoutCompositeDilateShader, "/Plugin/HoldoutComposite/Private/HoldoutCompositeDilate.usf", "MainCS", SF_Compute);

class FHoldoutCompositeGammaShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHoldoutCompositeGammaShader);
	SHADER_USE_PARAMETER_STRUCT(FHoldoutCompositeGammaShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		SHADER_PARAMETER(FIntPoint, Dimensions)
		SHADER_PARAMETER(float, GammaPower)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FHoldoutCompositeGammaShader, "/Plugin/HoldoutComposite/Private/HoldoutCompositeGamma.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FHoldoutCompositeCommonParameters, )
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Composite)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, CompositeTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, CompositeSampler)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DistortingDisplacementTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, DistortingDisplacementSampler)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UndistortingDisplacementTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, UndistortingDisplacementSampler)
END_SHADER_PARAMETER_STRUCT()

class FHoldoutCompositeSSRInputShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHoldoutCompositeSSRInputShader);
	SHADER_USE_PARAMETER_STRUCT(FHoldoutCompositeSSRInputShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FHoldoutCompositeCommonParameters, Common)
		SHADER_PARAMETER(float, LastGlobalExposure)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FHoldoutCompositeSSRInputShader, "/Plugin/HoldoutComposite/Private/HoldoutCompositeSSRInput.usf", "MainPS", SF_Pixel);

class FHoldoutCompositeFinalShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHoldoutCompositeFinalShader);
	SHADER_USE_PARAMETER_STRUCT(FHoldoutCompositeFinalShader, FGlobalShader);

	class FUseGlobalExposure : SHADER_PERMUTATION_BOOL("USE_GLOBAL_EXPOSURE");
	using FPermutationDomain = TShaderPermutationDomain<FUseGlobalExposure>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FHoldoutCompositeCommonParameters, Common)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)
		SHADER_PARAMETER(FUint32Vector, Encodings)
		SHADER_PARAMETER(FVector3f, DisplayGamma)
		SHADER_PARAMETER(uint32, bApplyTSRLensDistortion)
		SHADER_PARAMETER(uint32, bIsCustomRenderPassTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FHoldoutCompositeFinalShader, "/Plugin/HoldoutComposite/Private/HoldoutCompositeFinal.usf", "MainPS", SF_Pixel);

namespace HoldoutComposite
{
	void AddDilatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef Input, FRDGTextureRef Output, ERHIFeatureLevel::Type FeatureLevel)
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FHoldoutCompositeDilate, "HoldoutComposite.Dilate");
		RDG_GPU_STAT_SCOPE(GraphBuilder, FHoldoutCompositeDilate);

		FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(FeatureLevel);
		const FIntPoint TextureSize = Input->Desc.Extent;

		FHoldoutCompositeDilateShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FHoldoutCompositeDilateShader::FParameters>();
		PassParameters->InputTexture = Input;
		PassParameters->RWOutputTexture = GraphBuilder.CreateUAV(Output);
		PassParameters->Dimensions = TextureSize;

		TShaderMapRef<FHoldoutCompositeDilateShader> ComputeShader(GlobalShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("HoldoutComposite.Dilate (%dx%d)", TextureSize.X, TextureSize.Y),
			GSupportsEfficientAsyncCompute ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute,
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(TextureSize, FHoldoutCompositeDilateShader::ThreadGroupSize)
		);
	}

	void AddGammaPass(FRDGBuilder& GraphBuilder, const FScreenPassViewInfo ViewInfo, FRDGTextureRef InOutTexture, float GammaPower)
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FHoldoutCompositeGamma, "HoldoutComposite.Gamma");
		RDG_GPU_STAT_SCOPE(GraphBuilder, FHoldoutCompositeGamma);

		FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(ViewInfo.FeatureLevel);
		FScreenPassRenderTarget Output = FScreenPassRenderTarget(InOutTexture, ERenderTargetLoadAction::ENoAction);
		FScreenPassTextureViewport Viewport = FScreenPassTextureViewport(InOutTexture);

		FHoldoutCompositeGammaShader::FParameters* Parameters = GraphBuilder.AllocParameters<FHoldoutCompositeGammaShader::FParameters>();
		Parameters->InputTexture = InOutTexture;
		Parameters->InputSampler = TStaticSamplerState<>::GetRHI();
		Parameters->GammaPower = GammaPower;
		Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FHoldoutCompositeGammaShader> PixelShader(GlobalShaderMap);
		AddDrawScreenPass(
			GraphBuilder,
			RDG_EVENT_NAME("HoldoutComposite.Gamma (%dx%d)", InOutTexture->Desc.Extent.X, InOutTexture->Desc.Extent.Y),
			ViewInfo,
			Viewport,
			Viewport,
			PixelShader,
			Parameters
		);
	}
}

class FHoldoutCompositeCustomRenderPass : public FCustomRenderPassBase
{
public:
	IMPLEMENT_CUSTOM_RENDER_PASS(FHoldoutCompositeCustomRenderPass);

	FHoldoutCompositeCustomRenderPass(const FIntPoint& InRenderTargetSize, FHoldoutCompositeSceneViewExtension* InParentExtension, FSceneView& InView)
		: FCustomRenderPassBase(TEXT("HoldoutCompositeCustomRenderPass"), ERenderMode::DepthAndBasePass, ERenderOutput::SceneColorAndAlpha, InRenderTargetSize)
		, ParentExtension(InParentExtension)
		, ViewId(InView.GetViewKey())
		, ViewFeatureLevel(InView.GetFeatureLevel())
	{
		bSceneColorWithTranslucent = true;
	}

	virtual void OnPreRender(FRDGBuilder& GraphBuilder) override
	{
		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(RenderTargetSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource);
		RenderTargetTexture = GraphBuilder.CreateTexture(TextureDesc, TEXT("HoldoutCompositeCustomTexture"));
		AddClearRenderTargetPass(GraphBuilder, RenderTargetTexture, FLinearColor::Black, FIntRect(FInt32Point(), RenderTargetSize));
	}

	virtual void OnPostRender(FRDGBuilder& GraphBuilder) override
	{
		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(RenderTargetTexture->Desc.Extent, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_UAV | TexCreate_ShaderResource | TexCreate_RenderTargetable);
		FRDGTextureRef Output = GraphBuilder.CreateTexture(TextureDesc, TEXT("HoldoutCompositeProcessedTexture"));

		HoldoutComposite::AddDilatePass(GraphBuilder, RenderTargetTexture, Output, ViewFeatureLevel);

		ParentExtension->CollectCustomRenderTarget(ViewId, GraphBuilder.ConvertToExternalTexture(Output));
	}

private:

	FHoldoutCompositeSceneViewExtension* ParentExtension;
	const uint32 ViewId;
	const ERHIFeatureLevel::Type ViewFeatureLevel;
};

FHoldoutCompositeSceneViewExtension::FHoldoutCompositeSceneViewExtension(const FAutoRegister& AutoReg, UWorld* InWorld)
	: FWorldSceneViewExtension(AutoReg, InWorld)
{
	UHoldoutCompositePluginSettings* PluginSettings = GetMutableDefault<UHoldoutCompositePluginSettings>();
	check(PluginSettings);

#if WITH_EDITOR
	DefautSettingsChangeHandle = PluginSettings->OnDefaultCompositeSettingsChanged.AddLambda([this]
		{
			OverrideCompositeSettings_GameThread(GetDefault<UHoldoutCompositePluginSettings>()->DefaultCompositeSettings, MIN_int32);
		});
#endif

	CompositeSettings = CompositeSettings_RenderThread = PluginSettings->DefaultCompositeSettings;
}

FHoldoutCompositeSceneViewExtension::~FHoldoutCompositeSceneViewExtension()
{
#if WITH_EDITOR
	if (UHoldoutCompositePluginSettings* PluginSettings = GetMutableDefault<UHoldoutCompositePluginSettings>())
	{
		PluginSettings->OnDefaultCompositeSettingsChanged.Remove(DefautSettingsChangeHandle);
	}
#endif
}

void FHoldoutCompositeSceneViewExtension::RegisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents)
{
	check(IsInGameThread());

	for (UPrimitiveComponent* InPrimitiveComponent : InPrimitiveComponents)
	{
		if (!IsValid(InPrimitiveComponent))
		{
			continue;
		}

		if (!CompositePrimitives.Contains(InPrimitiveComponent))
		{
			CompositePrimitives.Add(InPrimitiveComponent);
		}

		// The SetHoldout() function makes changes only if the HoldoutState value differs from the current value.
		InPrimitiveComponent->SetHoldout(true);
	}
}

void FHoldoutCompositeSceneViewExtension::UnregisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents)
{
	check(IsInGameThread());

	for (UPrimitiveComponent* InPrimitiveComponent : InPrimitiveComponents)
	{
		if (!IsValid(InPrimitiveComponent))
		{
			continue;
		}

		if (CompositePrimitives.Contains(InPrimitiveComponent))
		{
			CompositePrimitives.Remove(InPrimitiveComponent);
		}

		// The SetHoldout() function makes changes only if the HoldoutState value differs from the current value.
		InPrimitiveComponent->SetHoldout(false);
	}
}

void FHoldoutCompositeSceneViewExtension::OverrideCompositeSettings_GameThread(const FHoldoutCompositeSettings& InSettings, int32 InPriority)
{
	check(IsInGameThread());

	if (InPriority >= CurrentSettingsPriority)
	{
		UpdateSettings_GameThread(InSettings, InPriority);
	}
}

void FHoldoutCompositeSceneViewExtension::ResetCompositeSettings_GameThread()
{
	check(IsInGameThread());

	const UHoldoutCompositePluginSettings* PluginSettings = GetDefault<UHoldoutCompositePluginSettings>();
	check(PluginSettings);

	UpdateSettings_GameThread(PluginSettings->DefaultCompositeSettings, MIN_int32);
}

void FHoldoutCompositeSceneViewExtension::SetCompositePostProcessMaterials_GameThread(const TArray<UMaterialInterface*>& InMaterials)
{
	check(IsInGameThread());

	FScopeLock Lock(&MaterialsCS);
	CompositeProcessMaterials.Reset();
	CompositeProcessMaterials.Append(InMaterials);
}

void FHoldoutCompositeSceneViewExtension::ResetCompositePostProcessMaterials_GameThread()
{
	check(IsInGameThread());

	FScopeLock Lock(&MaterialsCS);
	CompositeProcessMaterials.Reset();
}

void FHoldoutCompositeSceneViewExtension::SetCompositeTextureOverride_GameThread(UTexture* InTextureOverride)
{
	CompositeTextureOverride = InTextureOverride;
}

bool FHoldoutCompositeSceneViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	bool bIsActive = FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
	bIsActive &= !CompositePrimitives.IsEmpty() || CompositeTextureOverride.IsValid();
	bIsActive &= !IsHDREnabled();

	return bIsActive;
}


//~ Begin ISceneViewExtension Interface

int32 FHoldoutCompositeSceneViewExtension::GetPriority() const
{
	return GetSettings().CompositePassPriority;
}

void FHoldoutCompositeSceneViewExtension::SetupViewFamily(FSceneViewFamily& InViewFamily)
{

}

void FHoldoutCompositeSceneViewExtension::SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)
{
	// Skip custom render pass since we'll use the composite texture override directly
	if (CompositeTextureOverride.IsValid())
	{
		return;
	}

	// Disable custom render pass for view families without primitive alpha holdout support.
	if (InViewFamily.EngineShowFlags.AllowPrimitiveAlphaHoldout == 0)
	{
		return;
	}

	const TWeakObjectPtr<UWorld> WorldPtr = GetWorld();
	check(WorldPtr.IsValid());

	TSet<FPrimitiveComponentId> HoldoutCompositePrimitiveIds;
	for (const TWeakObjectPtr<UPrimitiveComponent>& PrimitivePtr : CompositePrimitives)
	{
		TStrongObjectPtr<UPrimitiveComponent> Primitive = PrimitivePtr.Pin();
		// Collect only those primitives that use the bHoldout flag
		// The user can directly change this flag outside of this VE.
		if (Primitive.IsValid() && Primitive->bHoldout)
		{
			const FPrimitiveComponentId PrimId = Primitive->GetPrimitiveSceneId();

			if (InView.ShowOnlyPrimitives.IsSet())
			{
				if (InView.ShowOnlyPrimitives.GetValue().Contains(PrimId))
				{
					HoldoutCompositePrimitiveIds.Add(Primitive->GetPrimitiveSceneId());
				}
			}
			else if (!InView.HiddenPrimitives.Contains(PrimId))
			{
				HoldoutCompositePrimitiveIds.Add(Primitive->GetPrimitiveSceneId());
			}
		}
	}

	if (HoldoutCompositePrimitiveIds.IsEmpty())
	{
		return;
	}

	// Extract the custom render target size
	FIntPoint RenderTargetViewSize;
	if (InView.PrimaryScreenPercentageMethod == EPrimaryScreenPercentageMethod::TemporalUpscale)
	{
		// Note: This is equivalent to FViewInfo::GetSecondaryViewRectSize
		FIntRect OutputRect = FIntRect(0, 0,
			FMath::CeilToInt(InView.UnscaledViewRect.Width() * InViewFamily.SecondaryViewFraction),
			FMath::CeilToInt(InView.UnscaledViewRect.Height() * InViewFamily.SecondaryViewFraction)
		);
		QuantizeSceneBufferSize(OutputRect.Max, RenderTargetViewSize);
	}
	else
	{
		RenderTargetViewSize = InView.UnscaledViewRect.Size();
	}

	// Create a new custom render pass to render the composite primitive(s)
	FHoldoutCompositeCustomRenderPass* CustomRenderPass = new FHoldoutCompositeCustomRenderPass(
		RenderTargetViewSize,
		this,
		InView
	);

	FSceneInterface::FCustomRenderPassRendererInput PassInput{};
	PassInput.EngineShowFlags = InViewFamily.EngineShowFlags;
	PassInput.EngineShowFlags.DisableFeaturesForUnlit();
	PassInput.EngineShowFlags.SetTranslucency(true);
	PassInput.EngineShowFlags.SetUnlitViewmode(GetSettings().bEnableUnlitViewmode);
	PassInput.EngineShowFlags.SetAllowPrimitiveAlphaHoldout(false);
	PassInput.bOverridesPostVolumeUserFlags = GetSettings().bOverridesViewUserFlags;
	PassInput.PostVolumeUserFlags = GetSettings().CompositeViewUserFlags;
	// Note: Incoming view location is invalid for scene captures
	PassInput.ViewLocation = InView.ViewMatrices.GetViewOrigin();
	PassInput.ViewRotationMatrix = InView.ViewMatrices.GetViewMatrix().RemoveTranslation();
	PassInput.ViewRotationMatrix.RemoveScaling();

	// Note: Projection matrix here is without jitter, GetProjectionNoAAMatrix() is invalid (not yet available).
	PassInput.ProjectionMatrix = InView.ViewMatrices.GetProjectionMatrix();
	PassInput.ViewActor = InView.ViewActor;
	PassInput.ShowOnlyPrimitives = HoldoutCompositePrimitiveIds;
	PassInput.CustomRenderPass = CustomRenderPass;
	PassInput.bIsSceneCapture = true;

	WorldPtr.Get()->Scene->AddCustomRenderPass(&InViewFamily, PassInput);
}

void FHoldoutCompositeSceneViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& InView, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	constexpr bool bEvenIfPendingKill = false;
	constexpr bool bThreadsafeTest = true;
	bool bIsActive = static_cast<bool>(InView.Family->EngineShowFlags.AllowPrimitiveAlphaHoldout) &&
		(CustomRenderTargetPerView_RenderThread.Contains(InView.GetViewKey()) || CompositeTextureOverride.IsValid(bEvenIfPendingKill, bThreadsafeTest));

	if (!bIsActive)
	{
		// Early-out to avoid needless work in the post processing callback(s).
		return;
	}
	
	if (PassId == EPostProcessingPass::SSRInput && GetSettings().bUpdateSSR)
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::PostProcessPassSSRInput_RenderThread));
	}
	else if (PassId == EPostProcessingPass::Tonemap && GetSettings().CompositePassLocation == EHoldoutCompositePassLocation::AfterTonemap)
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::PostProcessCompositePass_RenderThread));
	}
	else if (PassId == EPostProcessingPass::VisualizeDepthOfField && GetSettings().CompositePassLocation == EHoldoutCompositePassLocation::EndOfPostProcessing)
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::PostProcessCompositePass_RenderThread));
	}
}

void FHoldoutCompositeSceneViewExtension::UpdateSettings_GameThread(const FHoldoutCompositeSettings& InSettings, int32 InPriority)
{
	CurrentSettingsPriority = InPriority;
	CompositeSettings = InSettings;
	
	ENQUEUE_RENDER_COMMAND(CopyHoldoutCompositeSettings)(
		[CompositeSettingsRT = InSettings, WeakThis = AsWeak()](FRHICommandListImmediate& RHICmdList)
		{
			const TSharedPtr<FHoldoutCompositeSceneViewExtension> SVE = StaticCastSharedPtr<FHoldoutCompositeSceneViewExtension>(WeakThis.Pin());
			if (SVE.IsValid())
			{
				SVE->CompositeSettings_RenderThread = CompositeSettingsRT;
			}
		});
}

const FHoldoutCompositeSettings& FHoldoutCompositeSceneViewExtension::GetSettings() const
{
	if (IsInRenderingThread())
	{
		return CompositeSettings_RenderThread;
	}
	
	checkf(IsInGameThread(), TEXT("Composite settings should only be access from the render thread and the game thread."));
	return CompositeSettings;
}

FRDGTextureRef FHoldoutCompositeSceneViewExtension::GetCompositeTexture(FRDGBuilder& GraphBuilder, const FSceneView& InView) const
{
	if (FRDGTextureRef TextureOverrideRDG = HoldoutComposite::GetTextureOverride_RenderThread(GraphBuilder, CompositeTextureOverride))
	{
		return TextureOverrideRDG;
	}

	FRDGTextureRef CustomRenderPassTexture = GSystemTextures.GetBlackAlphaOneDummy(GraphBuilder);

	const TRefCountPtr<IPooledRenderTarget>* CustomRenderPassRenderTargetPtr = CustomRenderTargetPerView_RenderThread.Find(InView.GetViewKey());
	if (CustomRenderPassRenderTargetPtr != nullptr)
	{
		CustomRenderPassTexture = GraphBuilder.RegisterExternalTexture(*CustomRenderPassRenderTargetPtr);
	}
	
	return CustomRenderPassTexture;
}

FHoldoutCompositeCommonParameters FHoldoutCompositeSceneViewExtension::BuildCommonCompositeParameters(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FScreenPassTexture& SceneColor, const FScreenPassTexture& CompositeTexture, const FScreenPassRenderTarget& Output, bool bIsSceneColorUndistorted)
{
	const FLensDistortionLUT& LensDistortionLUT = LensDistortion::GetLUTUnsafe(InView);
	const bool bLensDistortionInTSR = (LensDistortion::GetPassLocationUnsafe(InView) == LensDistortion::EPassLocation::TSR);

	FHoldoutCompositeCommonParameters CommonParameters;
	CommonParameters.Input = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(SceneColor));
	CommonParameters.Composite = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(CompositeTexture));
	CommonParameters.Output = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));
	CommonParameters.InputTexture = SceneColor.Texture;
	CommonParameters.InputSampler = bIsSceneColorUndistorted ? TStaticSamplerState<SF_Bilinear, AM_Mirror, AM_Mirror>::GetRHI() : TStaticSamplerState<SF_Point>::GetRHI();
	CommonParameters.CompositeTexture = CompositeTexture.Texture;
	CommonParameters.CompositeSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	CommonParameters.UndistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
	CommonParameters.UndistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	CommonParameters.DistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
	CommonParameters.DistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	if (LensDistortionLUT.IsEnabled() && bLensDistortionInTSR)
	{
		CommonParameters.DistortingDisplacementTexture = LensDistortionLUT.DistortingDisplacementTexture;
		CommonParameters.UndistortingDisplacementTexture = LensDistortionLUT.UndistortingDisplacementTexture;
	}

	return CommonParameters;
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::PostProcessPassSSRInput_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, FHoldoutCompositeSSRInput, "HoldoutComposite.SSRInput");
	RDG_GPU_STAT_SCOPE(GraphBuilder, FHoldoutCompositeSSRInput);

	FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());

	FScreenPassTexture SceneColor = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	check(SceneColor.IsValid());
	FScreenPassTexture CompositeTexture{ GetCompositeTexture(GraphBuilder, InView) };
	FScreenPassRenderTarget Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, SceneColor, InView.GetOverwriteLoadAction(), TEXT("HoldoutCompositeSSRInputRT"));

	FHoldoutCompositeSSRInputShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FHoldoutCompositeSSRInputShader::FParameters>();
	constexpr bool bIsSceneColorUndistorted = true;
	PassParameters->Common = BuildCommonCompositeParameters(GraphBuilder, InView, SceneColor, CompositeTexture, Output, bIsSceneColorUndistorted);
	PassParameters->LastGlobalExposure = GetSettings().bFollowSceneExposure ? InView.GetLastEyeAdaptationExposure() : 1.0f;
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

	TShaderMapRef<FHoldoutCompositeSSRInputShader> PixelShader(GlobalShaderMap);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GlobalShaderMap,
		RDG_EVENT_NAME("HoldoutComposite.SSRInput (%dx%d) PS",
			Output.ViewRect.Width(), Output.ViewRect.Height()),
		PixelShader,
		PassParameters,
		Output.ViewRect
	);

	return Output;
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::PostProcessCompositePass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, FHoldoutCompositeFinal, "HoldoutComposite.Final");
	RDG_GPU_STAT_SCOPE(GraphBuilder, FHoldoutCompositeFinal);
	using namespace HoldoutComposite;

	FScreenPassTexture SceneColor = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	check(SceneColor.IsValid());

	FScreenPassTexture CompositeTexture{ GetCompositeTexture(GraphBuilder, InView) };

	{
		FScopeLock Lock(&MaterialsCS);
		for (const TWeakObjectPtr<UMaterialInterface>& MaterialPtr : CompositeProcessMaterials)
		{
			TStrongObjectPtr<UMaterialInterface> Material = MaterialPtr.Pin();
			if (Material.IsValid())
			{
				FPostProcessMaterialInputs PostProcessMaterialInputs;
				PostProcessMaterialInputs.SetInput(GraphBuilder, EPostProcessMaterialInput::SceneColor, CompositeTexture);
				PostProcessMaterialInputs.SceneTextures = Inputs.SceneTextures; //Note: these are invalid as they come from the main render, but validation-required.

				// Create our own output override to maintain UAV access
				FRDGTextureDesc OutputDesc = CompositeTexture.Texture->Desc;
				OutputDesc.Reset();
				OutputDesc.ClearValue = FClearValueBinding(FLinearColor::Black);
				OutputDesc.Format = SceneColor.Texture->Desc.Format;
				OutputDesc.Extent = CompositeTexture.ViewRect.Size();
				OutputDesc.Flags |= ETextureCreateFlags::RenderTargetable;
				PostProcessMaterialInputs.OverrideOutput = FScreenPassRenderTarget(GraphBuilder.CreateTexture(OutputDesc, TEXT("PostProcessMaterial")), CompositeTexture.ViewRect, InView.GetOverwriteLoadAction());

				CompositeTexture = AddPostProcessMaterialPass(GraphBuilder, InView, PostProcessMaterialInputs, Material.Get());
			}
		}
	}

	if (GetSettings().bApplyFXAA)
	{
		if (GetSettings().bLinearComposite)
		{
			// We gamma-encode the result so that FXAA can operate on non-linear colors
			HoldoutComposite::AddGammaPass(GraphBuilder, InView, CompositeTexture.Texture, 1.0f / HoldoutComposite::DefaultGamma);
		}

		static TConsoleVariableData<int32>* CVarFXAAQuality = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.FXAA.Quality"));

		FFXAAInputs PassInputs{};
		PassInputs.SceneColor = CompositeTexture;
		PassInputs.Quality = static_cast<EFXAAQuality>(FMath::Clamp(CVarFXAAQuality->GetValueOnRenderThread(), 0, 5));
		CompositeTexture = AddFXAAPass(GraphBuilder, InView, PassInputs);
	}

	FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
	const FSceneViewFamily* Family = InView.Family;

	FUint32Vector Encodings = FUint32Vector::ZeroValue; // ESceneColorSourceEncoding::Linear
	if ((Family->EngineShowFlags.Tonemapper == 0) || (Family->EngineShowFlags.PostProcessing == 0))
	{
		Encodings.X = static_cast<uint32>(ESourceEncoding::Gamma);
		Encodings.Y = static_cast<uint32>(ESourceEncoding::Gamma);
	}
	else if (Family->SceneCaptureSource == SCS_FinalColorLDR)
	{
		Encodings.X = static_cast<uint32>(ESourceEncoding::sRGB);
		Encodings.Y = static_cast<uint32>(ESourceEncoding::sRGB);
	}

	// Encodings.Z controls the encoding of the composite texture
	// A default value of 0 means that the composite is in linear color space
	if (!GetSettings().bLinearComposite)
	{
		// The composite texture is in the sRGB color space and must be encoded in the linear color space
		Encodings.Z = static_cast<uint32>(ESourceEncoding::sRGB);
	}
	else if(GetSettings().bApplyFXAA)
	{
		// FXAA received gamma-encoded colors, so we must linearize before compositing.
		Encodings.Z = static_cast<uint32>(ESourceEncoding::Gamma);
	}


	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, SceneColor, InView.GetOverwriteLoadAction(), TEXT("HoldoutCompositePassOutput"));
	}

	// Compositing pass
	{
		FHoldoutCompositeFinalShader::FPermutationDomain PermutationVector;
		PermutationVector.Set<FHoldoutCompositeFinalShader::FUseGlobalExposure>(GetSettings().bFollowSceneExposure);
		constexpr bool bEvenIfPendingKill = false;
		constexpr bool bThreadsafeTest = true;
		const bool bActiveTextureOverride = CompositeTextureOverride.IsValid(bEvenIfPendingKill, bThreadsafeTest);

		FHoldoutCompositeFinalShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FHoldoutCompositeFinalShader::FParameters>();
		PassParameters->View = InView.ViewUniformBuffer;
		PassParameters->Common = BuildCommonCompositeParameters(GraphBuilder, InView, SceneColor, CompositeTexture, Output);
		if (GetSettings().bFollowSceneExposure)
		{
			FRDGBufferRef EyeAdaptationBuffer = GraphBuilder.RegisterExternalBuffer(InView.GetEyeAdaptationBuffer(), ERDGBufferFlags::MultiFrame);
			PassParameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(EyeAdaptationBuffer);
		}
		PassParameters->Encodings = Encodings;
		PassParameters->DisplayGamma = FVector3f(Family->RenderTarget->GetDisplayGamma(), 1.0f / Family->RenderTarget->GetDisplayGamma(), HoldoutComposite::DefaultGamma);
		PassParameters->bApplyTSRLensDistortion = GetSettings().bApplyTSRLensDistortion;
		PassParameters->bIsCustomRenderPassTexture = !bActiveTextureOverride;
		PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FHoldoutCompositeFinalShader> PixelShader(GlobalShaderMap, PermutationVector);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GlobalShaderMap,
			RDG_EVENT_NAME("HoldoutComposite.Final (%dx%d) PS",
				Output.ViewRect.Width(), Output.ViewRect.Height()),
			PixelShader,
			PassParameters,
			Output.ViewRect
		);
	}

	return MoveTemp(Output);
}

void FHoldoutCompositeSceneViewExtension::PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily)
{
	// Cleanup invalid primitives.
	for (auto Iter = CompositePrimitives.CreateIterator(); Iter; ++Iter)
	{
		if (!Iter->IsValid())
		{
			Iter.RemoveCurrent();
		}
	}
}

void FHoldoutCompositeSceneViewExtension::PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
	CustomRenderTargetPerView_RenderThread.Remove(InView.GetViewKey());
}

