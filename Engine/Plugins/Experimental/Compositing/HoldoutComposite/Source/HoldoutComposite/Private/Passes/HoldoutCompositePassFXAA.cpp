// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/HoldoutCompositePassFXAA.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "PostProcess/PostProcessAA.h"
#include "PostProcess/PostProcessMaterialInputs.h"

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

DECLARE_GPU_STAT_NAMED(FHoldoutCompositeGamma, TEXT("HoldoutComposite.Gamma"));

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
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
	}
}


class FHoldoutCompositeFXAAPassProxy : public IHoldoutCompositePassProxy
{
public:
	using IHoldoutCompositePassProxy::IHoldoutCompositePassProxy;

	bool bLinearSourceColors;
	int32 Quality;

	FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const override
	{
		const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));

		static constexpr float DefaultGamma = 2.2f;

		if (bLinearSourceColors)
		{
			// We gamma-encode the result so that FXAA can operate on non-linear colors
			UE::HoldoutComposite::Private::AddGammaPass(GraphBuilder, InView, Input.Texture, 1.0f / DefaultGamma);
		}

		FFXAAInputs PassInputs{};
		PassInputs.SceneColor = Input;
		PassInputs.Quality = static_cast<EFXAAQuality>(Quality);
		PassInputs.OverrideOutput = Inputs.OverrideOutput;

		FScreenPassTexture Output = AddFXAAPass(GraphBuilder, InView, PassInputs);

		if (bLinearSourceColors)
		{
			UE::HoldoutComposite::Private::AddGammaPass(GraphBuilder, InView, Output.Texture, DefaultGamma);
		}

		return MoveTemp(Output);
	}
};

UHoldoutCompositeFXAAPass::UHoldoutCompositeFXAAPass(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, bLinearSourceColors(true)
	, Quality(5)
{
}

UHoldoutCompositeFXAAPass::~UHoldoutCompositeFXAAPass() = default;

bool UHoldoutCompositeFXAAPass::GetProxy(FSceneRenderingBulkObjectAllocator& InFrameAllocator, IHoldoutCompositePassProxy*& OutProxy) const
{
	FHoldoutCompositeFXAAPassProxy* Proxy = InFrameAllocator.Create<FHoldoutCompositeFXAAPassProxy>(Input0);
	Proxy->Quality = Quality;
	Proxy->bLinearSourceColors = bLinearSourceColors;

	OutProxy = Proxy;
	return true;
}

