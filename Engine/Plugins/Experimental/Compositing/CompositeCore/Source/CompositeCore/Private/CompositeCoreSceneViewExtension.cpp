// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeCoreSceneViewExtension.h"

#include "CompositeCoreModule.h"

#include "CommonRenderResources.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Set.h"
#include "EngineUtils.h"
#include "Engine/Texture.h"
#include "HDRHelper.h"
#include "PixelShaderUtils.h"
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

	FCompositeCoreCustomRenderPass(const FIntPoint& InRenderTargetSize, FCompositeCoreSceneViewExtension* InParentExtension, const FSceneView& InView, int32 InDilationSize)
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

void FCompositeCoreSceneViewExtension::SetPostRenderWork_GameThread(UE::CompositeCore::FPostRenderWork&& InWork)
{
	ENQUEUE_RENDER_COMMAND(CopyCompositeCoreRenderWork)(
		[InWork = MoveTemp(InWork), WeakThis = AsWeak()](FRHICommandListImmediate& RHICmdList) mutable
		{
			TSharedPtr<FCompositeCoreSceneViewExtension> SVE = StaticCastSharedPtr<FCompositeCoreSceneViewExtension>(WeakThis.Pin());
			if (SVE.IsValid())
			{
				SVE->ExternalInputs_RenderThread.Reset();

				for (int32 Index=0; Index < InWork.ExternalInputs.Num(); ++Index)
				{
					TStrongObjectPtr<UTexture> ExternalInput = InWork.ExternalInputs[Index].Pin();
					
					if (ExternalInput.IsValid())
					{
						if (FTextureResource* TexResource = ExternalInput->GetResource())
						{
							const int32 ExternalId = UE::CompositeCore::EXTERNAL_RANGE_START_ID + Index;
							SVE->ExternalInputs_RenderThread.Add(ExternalId, CreateRenderTarget(TexResource->GetTextureRHI(), TEXT("CompositeExternalInput")));
						}
					}
				}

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
				SVE->ExternalInputs_RenderThread.Reset();
			}
		});
}

void FCompositeCoreSceneViewExtension::SetBuiltInRenderPassOptions_GameThread(const UE::CompositeCore::FBuiltInRenderPassOptions& InOptions)
{
	BuiltInRenderPassOptions = InOptions;
}

/* Called by the custom render pass to store its view render target for this frame. */

void FCompositeCoreSceneViewExtension::CollectCustomRenderTarget(uint32 InViewId, const TRefCountPtr<IPooledRenderTarget>& InRenderTarget)
{
	CustomRenderTargetPerView_RenderThread.Add(InViewId, InRenderTarget);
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
}

void FCompositeCoreSceneViewExtension::BeginRenderViewFamily(FSceneViewFamily& InViewFamily)
{
	// Disable custom render pass for view families without primitive alpha holdout support.
	if (InViewFamily.EngineShowFlags.AllowPrimitiveAlphaHoldout == 0)
	{
		return;
	}

	const TWeakObjectPtr<UWorld> WorldPtr = GetWorld();
	check(WorldPtr.IsValid());

	for (int32 ViewIndex = 0; ViewIndex < InViewFamily.Views.Num(); ++ViewIndex)
	{
		const FSceneView& InView = *InViewFamily.Views[ViewIndex];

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

	if (GetRenderWork().FramePasses.Contains(PassId))
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FCompositeCoreSceneViewExtension::PostProcessWork_RenderThread, PassId));
	}
}

bool FCompositeCoreSceneViewExtension::IsActiveForView(const FSceneView& InView) const
{
	bool bIsActive = InView.Family->bIsMainViewFamily;
	bIsActive &= !InView.bIsSceneCapture;
	bIsActive &= static_cast<bool>(InView.Family->EngineShowFlags.AllowPrimitiveAlphaHoldout);
	bIsActive &= CustomRenderTargetPerView_RenderThread.Contains(InView.GetViewKey()) || !ExternalInputs_RenderThread.IsEmpty();

	return bIsActive;
}

TSortedMap<int32, FScreenPassTextureSlice> FCompositeCoreSceneViewExtension::CreateInputOverridesMap(FRDGBuilder& GraphBuilder, const FSceneView& InView) const
{
	using namespace UE::CompositeCore;

	TSortedMap<int32, FScreenPassTextureSlice> InputOverrides;
	InputOverrides.Reserve(2 + ExternalInputs_RenderThread.Num());

	{
		FScreenPassTexture ScreenTex = FScreenPassTexture{ GSystemTextures.GetBlackDummy(GraphBuilder) };
		InputOverrides.Emplace(BUILT_IN_EMPTY_ID, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, ScreenTex));
	}

	const TRefCountPtr<IPooledRenderTarget>* CompositeRenderPassPtr = CustomRenderTargetPerView_RenderThread.Find(InView.GetViewKey());
	if (CompositeRenderPassPtr != nullptr)
	{
		const FScreenPassTexture ScreenTex = FScreenPassTexture{ GraphBuilder.RegisterExternalTexture(*CompositeRenderPassPtr) };
		InputOverrides.Emplace(BUILT_IN_CRP_ID, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, ScreenTex));
	}

	for (const auto& Pair : ExternalInputs_RenderThread)
	{
		const FScreenPassTexture ScreenTex = FScreenPassTexture{ GraphBuilder.RegisterExternalTexture(Pair.Value) };
		InputOverrides.Emplace(Pair.Key, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, ScreenTex));
	}

	return InputOverrides;
}

bool FCompositeCoreSceneViewExtension::ApplyPasses_Recursive(FRDGBuilder& GraphBuilder, const FSceneView& InView,
	const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation,
	const TArray<const FCompositeCorePassProxy*> InPasses, const TSortedMap<int32, FScreenPassTextureSlice>& InputOverrides,
	const FIntRect& SceneColorRect, int32 RecursionLevel, FScreenPassTexture& Output)
{
	if (InPasses.IsEmpty())
	{
		return false;
	}

	// Default pass inputs
	FPostProcessMaterialInputs BasePassInputs = Inputs;
	
	// Iterate over all passes
	for (int32 Index = 0; Index < InPasses.Num(); ++Index)
	{
		const FCompositeCorePassProxy* Pass = InPasses[Index];
		
		// Output override only applies to the (base) last pass
		const bool bIsLastPass = (Index == InPasses.Num() - 1) && (RecursionLevel == 0);

		// Update inputs for the current pass
		FPostProcessMaterialInputs PassInputs = BasePassInputs;

		for (int32 InputIndex = 0; InputIndex < Pass->GetNumInputs(); ++InputIndex)
		{
			if (!ensureMsgf(InputIndex <= static_cast<int32>(EPostProcessMaterialInput::Velocity), TEXT("Inputs exceeding the number of post-process material inputs is currently not allowed.")))
			{
				break;
			}

			// Apply input overrides
			const UE::CompositeCore::FPassInput& PassInput = Pass->GetPassInput(InputIndex);
			if (PassInput.IsSet())
			{
				if (const FScreenPassTextureSlice* SliceInput = InputOverrides.Find(PassInput.GetValue().Id))
				{
					PassInputs.SetInput(static_cast<EPostProcessMaterialInput>(InputIndex), *SliceInput);
				}
			}

			// Recursively apply sub-passes per input index, automatically overriding inputs.
			const TArray<const FCompositeCorePassProxy*>* SubPasses = Pass->GetSubPasses(InputIndex);
			if (SubPasses)
			{
				FScreenPassTexture SubPassOutput;
				if (ApplyPasses_Recursive(GraphBuilder, InView, Inputs, InLocation, *SubPasses, InputOverrides, SceneColorRect, RecursionLevel + 1, SubPassOutput))
				{
					PassInputs.SetInput(static_cast<EPostProcessMaterialInput>(InputIndex), FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, SubPassOutput));
				}
			}
		}

		// Only apply the output override on the last pass
		if (!bIsLastPass)
		{
			PassInputs.OverrideOutput = FScreenPassRenderTarget{};
		}

		// Register pass and update output
		Output = Pass->Add(GraphBuilder, InView, PassInputs, SceneColorRect, InLocation);

		// Update input 0 for the next pass
		BasePassInputs.SetInput(EPostProcessMaterialInput::SceneColor, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Output));
	}

	return true;
}

FScreenPassTexture FCompositeCoreSceneViewExtension::PostProcessWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation)
{
	using namespace UE::CompositeCore;

	TSortedMap<int32, FScreenPassTextureSlice> InputOverrides = CreateInputOverridesMap(GraphBuilder, InView);
	const FIntRect& SceneColorRect = Inputs.GetInput(EPostProcessMaterialInput::SceneColor).ViewRect;
	const TArray<const FCompositeCorePassProxy*>& Passes = GetRenderWork().FramePasses[InLocation];

	FScreenPassTexture Output;
	
	constexpr int32 RecursionLevel = 0;
	ApplyPasses_Recursive(GraphBuilder, InView, Inputs, InLocation, Passes, InputOverrides, SceneColorRect, RecursionLevel, Output);

	if (Output.IsValid())
	{
		return MoveTemp(Output);
	}
	else
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}
}

void FCompositeCoreSceneViewExtension::PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily)
{

}

void FCompositeCoreSceneViewExtension::PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
	CustomRenderTargetPerView_RenderThread.Remove(InView.GetViewKey());
}

