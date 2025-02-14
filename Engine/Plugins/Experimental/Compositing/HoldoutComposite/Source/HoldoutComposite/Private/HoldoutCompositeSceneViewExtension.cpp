// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutCompositeSceneViewExtension.h"

#include "HoldoutCompositeModule.h"
#include "HoldoutComposite.h"

#include "CommonRenderResources.h"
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
#include "PostProcess/PostProcessMaterialInputs.h"
#include "Rendering/CustomRenderPass.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SystemTextures.h"
#include "TextureResource.h"

DECLARE_GPU_STAT_NAMED(FHoldoutCompositeDilate, TEXT("HoldoutComposite.Dilate"));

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

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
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

			FRDGTextureDesc GetPostProcessingDesc(FRDGTextureDesc InDesc, EPixelFormat InOutputFormat)
			{
				FRDGTextureDesc OutputDesc = InDesc;
				OutputDesc.Dimension = ETextureDimension::Texture2D;
				OutputDesc.ArraySize = 1;

				OutputDesc.Reset();
				if (InOutputFormat != PF_Unknown)
				{
					OutputDesc.Format = InOutputFormat;
				}
				OutputDesc.ClearValue = FClearValueBinding(FLinearColor::Black);
				OutputDesc.Flags &= (~ETextureCreateFlags::FastVRAM);

				return OutputDesc;
			}
		}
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

		UE::HoldoutComposite::Private::AddDilatePass(GraphBuilder, RenderTargetTexture, Output, ViewFeatureLevel);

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
}

FHoldoutCompositeSceneViewExtension::~FHoldoutCompositeSceneViewExtension() = default;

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

void FHoldoutCompositeSceneViewExtension::SetCompositeTextureOverride_GameThread(UTexture* InTextureOverride)
{
	CompositeTextureOverride = InTextureOverride;
}

void FHoldoutCompositeSceneViewExtension::RegisterActorRenderWork_GameThread(UE::HoldoutComposite::Private::FRenderWork&& InWork, TOptional<int32> InViewUserFlagsOverride)
{
	ViewUserFlagsOverride_GameThread = InViewUserFlagsOverride;

	ENQUEUE_RENDER_COMMAND(CopyHoldoutCompositeRenderWork)(
		[InWork = MoveTemp(InWork), WeakThis = AsWeak()](FRHICommandListImmediate& RHICmdList) mutable
		{
			TSharedPtr<FHoldoutCompositeSceneViewExtension> SVE = StaticCastSharedPtr<FHoldoutCompositeSceneViewExtension>(WeakThis.Pin());
			if (SVE.IsValid())
			{
				SVE->ActorWork_RenderThread = MoveTemp(InWork);
			}
		});
}

void FHoldoutCompositeSceneViewExtension::RegisterActorRenderWork_GameThread()
{
	ENQUEUE_RENDER_COMMAND(CopyHoldoutCompositeRenderWork)(
		[WeakThis = AsWeak()](FRHICommandListImmediate& RHICmdList)
		{
			TSharedPtr<FHoldoutCompositeSceneViewExtension> SVE = StaticCastSharedPtr<FHoldoutCompositeSceneViewExtension>(WeakThis.Pin());
			if (SVE.IsValid())
			{
				SVE->ActorWork_RenderThread.Reset();
			}
		});
}

bool FHoldoutCompositeSceneViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	bool bIsActive = FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
	bIsActive &= !CompositePrimitives.IsEmpty();
	bIsActive &= !IsHDREnabled();

	return bIsActive;
}


//~ Begin ISceneViewExtension Interface

int32 FHoldoutCompositeSceneViewExtension::GetPriority() const
{
	return GetDefault<UHoldoutCompositePluginSettings>()->SceneViewExtensionPriority;
}

const UE::HoldoutComposite::Private::FRenderWork& FHoldoutCompositeSceneViewExtension::GetRenderWork() const
{
	if (ActorWork_RenderThread.IsSet())
	{
		return ActorWork_RenderThread.GetValue();
	}
	else
	{
		return UE::HoldoutComposite::Private::FRenderWork::GetDefault();
	}
}

void FHoldoutCompositeSceneViewExtension::SetupViewFamily(FSceneViewFamily& InViewFamily)
{

}

void FHoldoutCompositeSceneViewExtension::SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)
{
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

	const UHoldoutCompositePluginSettings* PluginSettings = GetDefault<UHoldoutCompositePluginSettings>();
	check(PluginSettings);

	FSceneInterface::FCustomRenderPassRendererInput PassInput{};
	PassInput.EngineShowFlags = InViewFamily.EngineShowFlags;
	PassInput.EngineShowFlags.DisableFeaturesForUnlit();
	PassInput.EngineShowFlags.SetTranslucency(true);
	PassInput.EngineShowFlags.SetUnlitViewmode(PluginSettings->bEnableUnlitViewmode);
	PassInput.EngineShowFlags.SetAllowPrimitiveAlphaHoldout(false);
	if (ViewUserFlagsOverride_GameThread.IsSet())
	{
		PassInput.bOverridesPostVolumeUserFlags = true;
		PassInput.PostVolumeUserFlags = ViewUserFlagsOverride_GameThread.GetValue();
	}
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

void FHoldoutCompositeSceneViewExtension::PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily)
{
}

void FHoldoutCompositeSceneViewExtension::PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
}

void FHoldoutCompositeSceneViewExtension::PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessingInputs& Inputs)
{
}

void FHoldoutCompositeSceneViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& InView, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	if (!IsActiveForView(InView))
	{
		return;
	}
	
	if (PassId == EPostProcessingPass::BeforeDOF)
	{
		// We use BeforeDOF as an input processing step for simplicity, since PrePostProcessPass_RenderThread has a different interface.
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::InputProcessing_RenderThread));
	}
	if (PassId == EPostProcessingPass::SSRInput && GetRenderWork().FramePasses.Contains(ISceneViewExtension::EPostProcessingPass::SSRInput))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::SSRInputWork_RenderThread));
	}
	else if (PassId == EPostProcessingPass::Tonemap && GetRenderWork().FramePasses.Contains(ISceneViewExtension::EPostProcessingPass::Tonemap))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::TonemapWork_RenderThread));
	}
	else if (PassId == EPostProcessingPass::VisualizeDepthOfField && GetRenderWork().FramePasses.Contains(ISceneViewExtension::EPostProcessingPass::VisualizeDepthOfField))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FHoldoutCompositeSceneViewExtension::EndOfPostProcessing_RenderThread));
	}
}

bool FHoldoutCompositeSceneViewExtension::IsActiveForView(const FSceneView& InView) const
{
	constexpr bool bEvenIfPendingKill = false;
	constexpr bool bThreadSafeTest = true;

	bool bIsActive = InView.Family->bIsMainViewFamily;
	bIsActive &= !InView.bIsSceneCapture;
	bIsActive &= static_cast<bool>(InView.Family->EngineShowFlags.AllowPrimitiveAlphaHoldout);
	bIsActive &= CustomRenderTargetPerView_RenderThread.Contains(InView.GetViewKey()) || CompositeTextureOverride.IsValid(bEvenIfPendingKill, bThreadSafeTest);

	return bIsActive;
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::InputProcessing_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	using namespace UE::HoldoutComposite::Private;

	// Reset composite textures for view.
	// NOTE: all post-processing SVE callbacks occur on *the same view*, so this is allowed.
	CompositeRenderPass_RenderThread = CompositeTexture_RenderThread = FScreenPassTexture();

	// Prepare texture inputs for following post-processing passes
	{
		const TRefCountPtr<IPooledRenderTarget>* CompositeRenderPassPtr = CustomRenderTargetPerView_RenderThread.Find(InView.GetViewKey());
		if (CompositeRenderPassPtr != nullptr)
		{
			CompositeRenderPass_RenderThread = FScreenPassTexture{ GraphBuilder.RegisterExternalTexture(*CompositeRenderPassPtr) };
		}

		constexpr bool bEvenIfPendingKill = false;
		constexpr bool bThreadSafeTest = true;
		if (CompositeTextureOverride.IsValid(bEvenIfPendingKill, bThreadSafeTest))
		{
			if (FTextureResource* TextureResource = CompositeTextureOverride.GetEvenIfUnreachable()->GetResource())
			{
				const FTextureRHIRef& TextureRHI = TextureResource->GetTextureRHI();
				if (TextureRHI.IsValid())
				{
					FRDGTextureRef CompositeTextureRDG = GraphBuilder.FindExternalTexture(TextureRHI.GetReference());

					if (CompositeTextureRDG == nullptr)
					{
						CompositeTextureRDG = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TextureRHI.GetReference(), TEXT("CompositeTextureOverride")));
					}
					
					FScreenPassTexture Input{ CompositeTextureRDG };
					
					const FScreenPassTextureSlice SceneColorSlice = Inputs.GetInput(EPostProcessMaterialInput::SceneColor);
					const FScreenPassTextureViewport SceneColorViewport = FScreenPassTextureViewport(SceneColorSlice);

					FRDGTextureDesc OutputDesc = GetPostProcessingDesc(SceneColorSlice.TextureSRV->Desc.Texture->Desc, Inputs.OutputFormat);
					FScreenPassRenderTarget Output = FScreenPassRenderTarget(GraphBuilder.CreateTexture(OutputDesc, TEXT("CompositeTextureCopy")), SceneColorViewport.Rect, InView.GetOverwriteLoadAction());
	
					// TODO: We could avoid the copy if the texture override format is usable as scene color.
					{
						const FScreenPassTextureViewport InputViewport(Input);
						const FScreenPassTextureViewport OutputViewport(Output);

						TShaderMapRef<FCopyRectPS> PixelShader(GetGlobalShaderMap(InView.GetFeatureLevel()));

						FCopyRectPS::FParameters* Parameters = GraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
						Parameters->InputTexture = Input.Texture;
						Parameters->InputSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
						Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

						AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DrawTexture"), InView, OutputViewport, InputViewport, PixelShader, Parameters);
					}

					CompositeTexture_RenderThread = Output;
				}
			}
		}
	}

	// Texture processing
	for (TPair<EHoldoutCompositePassInput, TArray<const IHoldoutCompositePassProxy*>> Processing : GetRenderWork().InputProcessing)
	{
		const EHoldoutCompositePassInput ActiveTextureInput = Processing.Key;
		const TArray<const IHoldoutCompositePassProxy*>& Passes = Processing.Value;

		if (!ensureMsgf(ActiveTextureInput != EHoldoutCompositePassInput::Default, TEXT("Processing is expected to run on composite textures.")))
		{
			continue;
		}

		TSortedMap<EHoldoutCompositePassInput, FScreenPassTextureSlice> TextureInputs;
		if (CompositeRenderPass_RenderThread.IsValid())
		{
			TextureInputs.Emplace(EHoldoutCompositePassInput::CompositeRenderPass, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeRenderPass_RenderThread));
		}
		if (CompositeTexture_RenderThread.IsValid())
		{
			TextureInputs.Emplace(EHoldoutCompositePassInput::CompositeTexture, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeTexture_RenderThread));
		}

		FScreenPassTexture Output;

		for (const IHoldoutCompositePassProxy* Pass : Passes)
		{
			if (FScreenPassTextureSlice* SliceInput = TextureInputs.Find(ActiveTextureInput))
			{
				FPostProcessMaterialInputs PassInputs = Inputs;
				PassInputs.SetInput(EPostProcessMaterialInput::SceneColor, *SliceInput);
				PassInputs.OverrideOutput = FScreenPassRenderTarget{};

				// Register pass and update output
				Output = Pass->Add(GraphBuilder, InView, PassInputs, ISceneViewExtension::EPostProcessingPass::BeforeDOF);

				// Update active input for the next pass
				TextureInputs[ActiveTextureInput] = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Output);
			}
		}

		// Update composite textures for later callbacks in post-processing
		if (Output.IsValid())
		{
			switch (ActiveTextureInput)
			{
			case EHoldoutCompositePassInput::CompositeRenderPass:
				CompositeRenderPass_RenderThread = Output;
				break;
			case EHoldoutCompositePassInput::CompositeTexture:
				CompositeTexture_RenderThread = Output;
				break;

			default:
				checkNoEntry();
				break;
			}
		}
	}

	return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::PostProcessWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation)
{
	using namespace UE::HoldoutComposite::Private;

	TSortedMap<EHoldoutCompositePassInput, FScreenPassTextureSlice> TextureInputs;
	TextureInputs.Emplace(EHoldoutCompositePassInput::Default, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	if (CompositeRenderPass_RenderThread.IsValid())
	{
		TextureInputs.Emplace(EHoldoutCompositePassInput::CompositeRenderPass, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeRenderPass_RenderThread));
	}
	if (CompositeTexture_RenderThread.IsValid())
	{
		TextureInputs.Emplace(EHoldoutCompositePassInput::CompositeTexture, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeTexture_RenderThread));
	}

	FScreenPassTexture Output;
	const TArray<const IHoldoutCompositePassProxy*>& Passes = GetRenderWork().FramePasses[InLocation];
	for (int32 Index = 0; Index < Passes.Num(); ++Index)
	{
		const IHoldoutCompositePassProxy* Pass = Passes[Index];
		const bool bIsLastPass = (Index == Passes.Num() - 1);

		// Update pass inputs
		FPostProcessMaterialInputs PassInputs = Inputs;
		int32 ConnectedInputs = 0;
		for (int32 InputIndex = 0; InputIndex < Pass->GetNumInputs() && InputIndex < TextureInputs.Num(); ++InputIndex)
		{
			if (FScreenPassTextureSlice* SliceInput = TextureInputs.Find(Pass->GetPassInput(InputIndex)))
			{
				PassInputs.SetInput(static_cast<EPostProcessMaterialInput>(InputIndex), *SliceInput);
				ConnectedInputs++;
			}
		}

		if (ConnectedInputs == 0)
		{
			continue;
		}

		// Only apply the output override on the last pass
		if (!bIsLastPass)
		{
			PassInputs.OverrideOutput = FScreenPassRenderTarget{};
		}

		// Register pass and update output
		Output = Pass->Add(GraphBuilder, InView, PassInputs, InLocation);

		// Update input 0 for the next pass
		TextureInputs[EHoldoutCompositePassInput::Default] = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Output);
	}

	if (Output.IsValid())
	{
		return MoveTemp(Output);
	}
	else
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::SSRInputWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	return PostProcessWork_RenderThread(GraphBuilder, InView, Inputs, ISceneViewExtension::EPostProcessingPass::SSRInput);
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::TonemapWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	return PostProcessWork_RenderThread(GraphBuilder, InView, Inputs, ISceneViewExtension::EPostProcessingPass::Tonemap);
}

FScreenPassTexture FHoldoutCompositeSceneViewExtension::EndOfPostProcessing_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	return PostProcessWork_RenderThread(GraphBuilder, InView, Inputs, ISceneViewExtension::EPostProcessingPass::VisualizeDepthOfField);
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

