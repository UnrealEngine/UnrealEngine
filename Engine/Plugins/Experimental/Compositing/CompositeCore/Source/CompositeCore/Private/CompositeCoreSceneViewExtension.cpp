// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeCoreSceneViewExtension.h"

#include "CompositeCoreModule.h"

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

DECLARE_GPU_STAT_NAMED(FCompositeCoreDilate, TEXT("CompositeCore.Dilate"));

class FCompositeCoreDilateShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositeCoreDilateShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositeCoreDilateShader, FGlobalShader);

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
IMPLEMENT_GLOBAL_SHADER(FCompositeCoreDilateShader, "/Plugin/CompositeCore/Private/CompositeCoreDilate.usf", "MainCS", SF_Compute);

namespace UE
{
	namespace CompositeCore
	{
		namespace Private
		{
			void AddDilatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef Input, FRDGTextureRef Output, ERHIFeatureLevel::Type FeatureLevel)
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeCoreDilate, "CompositeCore.Dilate");
				RDG_GPU_STAT_SCOPE(GraphBuilder, FCompositeCoreDilate);

				FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(FeatureLevel);
				const FIntPoint TextureSize = Input->Desc.Extent;

				FCompositeCoreDilateShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositeCoreDilateShader::FParameters>();
				PassParameters->InputTexture = Input;
				PassParameters->RWOutputTexture = GraphBuilder.CreateUAV(Output);
				PassParameters->Dimensions = TextureSize;

				TShaderMapRef<FCompositeCoreDilateShader> ComputeShader(GlobalShaderMap);
				FComputeShaderUtils::AddPass(
					GraphBuilder,
					RDG_EVENT_NAME("CompositeCore.Dilate (%dx%d)", TextureSize.X, TextureSize.Y),
					GSupportsEfficientAsyncCompute ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute,
					ComputeShader,
					PassParameters,
					FComputeShaderUtils::GetGroupCount(TextureSize, FCompositeCoreDilateShader::ThreadGroupSize)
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

class FCompositeCoreCustomRenderPass : public FCustomRenderPassBase
{
public:
	IMPLEMENT_CUSTOM_RENDER_PASS(FCompositeCoreCustomRenderPass);

	FCompositeCoreCustomRenderPass(const FIntPoint& InRenderTargetSize, FCompositeCoreSceneViewExtension* InParentExtension, FSceneView& InView, int32 InDilationSize)
		: FCustomRenderPassBase(TEXT("CompositeCoreCustomRenderPass"), ERenderMode::DepthAndBasePass, ERenderOutput::SceneColorAndAlpha, InRenderTargetSize)
		, ParentExtension(InParentExtension)
		, ViewId(InView.GetViewKey())
		, ViewFeatureLevel(InView.GetFeatureLevel())
		, DilationSize(InDilationSize)
	{
		bSceneColorWithTranslucent = true;
	}

	virtual void OnPreRender(FRDGBuilder& GraphBuilder) override
	{
		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(RenderTargetSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource);
		RenderTargetTexture = GraphBuilder.CreateTexture(TextureDesc, TEXT("CompositeCoreCustomTexture"));
		AddClearRenderTargetPass(GraphBuilder, RenderTargetTexture, FLinearColor::Black, FIntRect(FInt32Point(), RenderTargetSize));
	}

	virtual void OnPostRender(FRDGBuilder& GraphBuilder) override
	{
		const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(RenderTargetTexture->Desc.Extent, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_UAV | TexCreate_ShaderResource | TexCreate_RenderTargetable);
		FRDGTextureRef Output = GraphBuilder.CreateTexture(TextureDesc, TEXT("CompositeCoreProcessedTexture"));

		// TODO: Add support for wider dilation
		if (DilationSize > 0)
		{
			UE::CompositeCore::Private::AddDilatePass(GraphBuilder, RenderTargetTexture, Output, ViewFeatureLevel);
		}

		ParentExtension->CollectCustomRenderTarget(ViewId, GraphBuilder.ConvertToExternalTexture(Output));
	}

private:

	FCompositeCoreSceneViewExtension* ParentExtension;
	const uint32 ViewId;
	const ERHIFeatureLevel::Type ViewFeatureLevel;
	const int32 DilationSize;
};

FCompositeCoreSceneViewExtension::FCompositeCoreSceneViewExtension(const FAutoRegister& AutoReg, UWorld* InWorld)
	: FWorldSceneViewExtension(AutoReg, InWorld)
{
	BuiltInRenderPassOptions = UE::CompositeCore::FBuiltInRenderPassOptions{};
}

FCompositeCoreSceneViewExtension::~FCompositeCoreSceneViewExtension() = default;

void FCompositeCoreSceneViewExtension::RegisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents)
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

void FCompositeCoreSceneViewExtension::UnregisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents)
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

void FCompositeCoreSceneViewExtension::SetCompositeTextureOverride_GameThread(UTexture* InTextureOverride)
{
	CompositeTextureOverride = InTextureOverride;
}

void FCompositeCoreSceneViewExtension::SetPostRenderWork_GameThread(UE::CompositeCore::FPostRenderWork&& InWork)
{
	ENQUEUE_RENDER_COMMAND(CopyCompositeCoreRenderWork)(
		[InWork = MoveTemp(InWork), WeakThis = AsWeak()](FRHICommandListImmediate& RHICmdList) mutable
		{
			TSharedPtr<FCompositeCoreSceneViewExtension> SVE = StaticCastSharedPtr<FCompositeCoreSceneViewExtension>(WeakThis.Pin());
			if (SVE.IsValid())
			{
				SVE->PostRenderWork_RenderThread = MoveTemp(InWork);
			}
		});
}

void FCompositeCoreSceneViewExtension::ResetPostRenderWork_GameThread()
{
	ENQUEUE_RENDER_COMMAND(CopyCompositeCoreRenderWork)(
		[WeakThis = AsWeak()](FRHICommandListImmediate& RHICmdList)
		{
			TSharedPtr<FCompositeCoreSceneViewExtension> SVE = StaticCastSharedPtr<FCompositeCoreSceneViewExtension>(WeakThis.Pin());
			if (SVE.IsValid())
			{
				SVE->PostRenderWork_RenderThread.Reset();
			}
		});
}

void FCompositeCoreSceneViewExtension::SetBuiltInRenderPassOptions_GameThread(const UE::CompositeCore::FBuiltInRenderPassOptions& InOptions)
{
	BuiltInRenderPassOptions = InOptions;
}

bool FCompositeCoreSceneViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	bool bIsActive = FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
	bIsActive &= !CompositePrimitives.IsEmpty();
	bIsActive &= !IsHDREnabled();

	return bIsActive;
}


//~ Begin ISceneViewExtension Interface

int32 FCompositeCoreSceneViewExtension::GetPriority() const
{
	return GetDefault<UCompositeCorePluginSettings>()->SceneViewExtensionPriority;
}

const UE::CompositeCore::FPostRenderWork& FCompositeCoreSceneViewExtension::GetRenderWork() const
{
	if (PostRenderWork_RenderThread.IsSet())
	{
		return PostRenderWork_RenderThread.GetValue();
	}
	else
	{
		return UE::CompositeCore::FPostRenderWork::GetDefault();
	}
}

void FCompositeCoreSceneViewExtension::SetupViewFamily(FSceneViewFamily& InViewFamily)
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

void FCompositeCoreSceneViewExtension::SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)
{
	// Disable custom render pass for view families without primitive alpha holdout support.
	if (InViewFamily.EngineShowFlags.AllowPrimitiveAlphaHoldout == 0)
	{
		return;
	}

	const TWeakObjectPtr<UWorld> WorldPtr = GetWorld();
	check(WorldPtr.IsValid());

	TSet<FPrimitiveComponentId> CompositeCorePrimitiveIds;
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
					CompositeCorePrimitiveIds.Add(Primitive->GetPrimitiveSceneId());
				}
			}
			else if (!InView.HiddenPrimitives.Contains(PrimId))
			{
				CompositeCorePrimitiveIds.Add(Primitive->GetPrimitiveSceneId());
			}
		}
	}

	if (CompositeCorePrimitiveIds.IsEmpty())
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
	FCompositeCoreCustomRenderPass* CustomRenderPass = new FCompositeCoreCustomRenderPass(
		RenderTargetViewSize,
		this,
		InView,
		BuiltInRenderPassOptions.OutputDilationSize
	);

	FSceneInterface::FCustomRenderPassRendererInput PassInput{};
	PassInput.EngineShowFlags = InViewFamily.EngineShowFlags;
	PassInput.EngineShowFlags.DisableFeaturesForUnlit();
	PassInput.EngineShowFlags.SetTranslucency(true);
	PassInput.EngineShowFlags.SetUnlitViewmode(BuiltInRenderPassOptions.bEnableUnlitViewmode);
	PassInput.EngineShowFlags.SetAllowPrimitiveAlphaHoldout(false);
	if (BuiltInRenderPassOptions.ViewUserFlagsOverride.IsSet())
	{
		PassInput.bOverridesPostVolumeUserFlags = true;
		PassInput.PostVolumeUserFlags = BuiltInRenderPassOptions.ViewUserFlagsOverride.GetValue();
	}
	// Note: Incoming view location is invalid for scene captures
	PassInput.ViewLocation = InView.ViewMatrices.GetViewOrigin();
	PassInput.ViewRotationMatrix = InView.ViewMatrices.GetViewMatrix().RemoveTranslation();
	PassInput.ViewRotationMatrix.RemoveScaling();

	// Note: Projection matrix here is without jitter, GetProjectionNoAAMatrix() is invalid (not yet available).
	PassInput.ProjectionMatrix = InView.ViewMatrices.GetProjectionMatrix();
	PassInput.ViewActor = InView.ViewActor;
	PassInput.ShowOnlyPrimitives = CompositeCorePrimitiveIds;
	PassInput.CustomRenderPass = CustomRenderPass;
	PassInput.bIsSceneCapture = true;

	WorldPtr.Get()->Scene->AddCustomRenderPass(&InViewFamily, PassInput);
}

void FCompositeCoreSceneViewExtension::PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily)
{
}

void FCompositeCoreSceneViewExtension::PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
}

void FCompositeCoreSceneViewExtension::PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessingInputs& Inputs)
{
}

void FCompositeCoreSceneViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& InView, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	if (!IsActiveForView(InView))
	{
		return;
	}
	
	if (PassId == EPostProcessingPass::BeforeDOF)
	{
		// We use BeforeDOF as an input processing step for simplicity, since PrePostProcessPass_RenderThread has a different interface.
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FCompositeCoreSceneViewExtension::InputProcessing_RenderThread));
	}
	if (PassId == EPostProcessingPass::SSRInput && GetRenderWork().FramePasses.Contains(ISceneViewExtension::EPostProcessingPass::SSRInput))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FCompositeCoreSceneViewExtension::SSRInputWork_RenderThread));
	}
	else if (PassId == EPostProcessingPass::Tonemap && GetRenderWork().FramePasses.Contains(ISceneViewExtension::EPostProcessingPass::Tonemap))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FCompositeCoreSceneViewExtension::TonemapWork_RenderThread));
	}
	else if (PassId == EPostProcessingPass::VisualizeDepthOfField && GetRenderWork().FramePasses.Contains(ISceneViewExtension::EPostProcessingPass::VisualizeDepthOfField))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FCompositeCoreSceneViewExtension::EndOfPostProcessing_RenderThread));
	}
}

bool FCompositeCoreSceneViewExtension::IsActiveForView(const FSceneView& InView) const
{
	constexpr bool bEvenIfPendingKill = false;
	constexpr bool bThreadSafeTest = true;

	bool bIsActive = InView.Family->bIsMainViewFamily;
	bIsActive &= !InView.bIsSceneCapture;
	bIsActive &= static_cast<bool>(InView.Family->EngineShowFlags.AllowPrimitiveAlphaHoldout);
	bIsActive &= CustomRenderTargetPerView_RenderThread.Contains(InView.GetViewKey()) || CompositeTextureOverride.IsValid(bEvenIfPendingKill, bThreadSafeTest);

	return bIsActive;
}

FScreenPassTexture FCompositeCoreSceneViewExtension::InputProcessing_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	using namespace UE::CompositeCore::Private;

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
	for (TPair<ECompositeCorePassInput, TArray<const ICompositeCorePassProxy*>> Processing : GetRenderWork().InputProcessing)
	{
		const ECompositeCorePassInput ActiveTextureInput = Processing.Key;
		const TArray<const ICompositeCorePassProxy*>& Passes = Processing.Value;

		if (!ensureMsgf(ActiveTextureInput != ECompositeCorePassInput::Default, TEXT("Processing is expected to run on composite textures.")))
		{
			continue;
		}

		TSortedMap<ECompositeCorePassInput, FScreenPassTextureSlice> TextureInputs;
		if (CompositeRenderPass_RenderThread.IsValid())
		{
			TextureInputs.Emplace(ECompositeCorePassInput::CompositeRenderPass, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeRenderPass_RenderThread));
		}
		if (CompositeTexture_RenderThread.IsValid())
		{
			TextureInputs.Emplace(ECompositeCorePassInput::CompositeTexture, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeTexture_RenderThread));
		}

		FScreenPassTexture Output;

		for (const ICompositeCorePassProxy* Pass : Passes)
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
			case ECompositeCorePassInput::CompositeRenderPass:
				CompositeRenderPass_RenderThread = Output;
				break;
			case ECompositeCorePassInput::CompositeTexture:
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

FScreenPassTexture FCompositeCoreSceneViewExtension::PostProcessWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation)
{
	using namespace UE::CompositeCore::Private;

	TSortedMap<ECompositeCorePassInput, FScreenPassTextureSlice> TextureInputs;
	TextureInputs.Emplace(ECompositeCorePassInput::Default, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	if (CompositeRenderPass_RenderThread.IsValid())
	{
		TextureInputs.Emplace(ECompositeCorePassInput::CompositeRenderPass, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeRenderPass_RenderThread));
	}
	if (CompositeTexture_RenderThread.IsValid())
	{
		TextureInputs.Emplace(ECompositeCorePassInput::CompositeTexture, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, CompositeTexture_RenderThread));
	}

	FScreenPassTexture Output;
	const TArray<const ICompositeCorePassProxy*>& Passes = GetRenderWork().FramePasses[InLocation];
	for (int32 Index = 0; Index < Passes.Num(); ++Index)
	{
		const ICompositeCorePassProxy* Pass = Passes[Index];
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
		TextureInputs[ECompositeCorePassInput::Default] = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Output);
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

FScreenPassTexture FCompositeCoreSceneViewExtension::SSRInputWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	return PostProcessWork_RenderThread(GraphBuilder, InView, Inputs, ISceneViewExtension::EPostProcessingPass::SSRInput);
}

FScreenPassTexture FCompositeCoreSceneViewExtension::TonemapWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	return PostProcessWork_RenderThread(GraphBuilder, InView, Inputs, ISceneViewExtension::EPostProcessingPass::Tonemap);
}

FScreenPassTexture FCompositeCoreSceneViewExtension::EndOfPostProcessing_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs)
{
	return PostProcessWork_RenderThread(GraphBuilder, InView, Inputs, ISceneViewExtension::EPostProcessingPass::VisualizeDepthOfField);
}

void FCompositeCoreSceneViewExtension::PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily)
{

}

void FCompositeCoreSceneViewExtension::PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
	CustomRenderTargetPerView_RenderThread.Remove(InView.GetViewKey());
}

