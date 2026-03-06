// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassAlphaTransform.h"

#include "Engine/Texture.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"

DECLARE_GPU_STAT_NAMED(FCompositeAlphaTransform, TEXT("Composite.AlphaTransform"));

class FCompositePassAlphaTransformShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassAlphaTransformShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassAlphaTransformShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(uint32, PremultOp)
		SHADER_PARAMETER(uint32, bInvertSourceAlpha)
		SHADER_PARAMETER(uint32, OverrideOutputAlpha)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositePassAlphaTransformShader, "/Plugin/Composite/Private/CompositeAlphaTransform.usf", "MainPS", SF_Pixel);


namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			FPassTexture FAlphaTransformPassProxy::Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeAlphaTransform, "Composite.AlphaTransform");

				check(ValidateInputs(Inputs));

				const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
				const FScreenPassTexture& InputTexture = Inputs[0].Texture;
				FScreenPassRenderTarget Output = Inputs.OverrideOutput;

				if (!Output.IsValid())
				{
					Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, InputTexture.Texture->Desc, TEXT("AlphaTransformCompositePass"));
				}

				FRHISamplerState* BilinearClampSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
				FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
				FCompositePassAlphaTransformShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositePassAlphaTransformShader::FParameters>();
				Parameters->Input = GetScreenPassTextureInput(InputTexture, BilinearClampSampler);
				Parameters->SvPositionToInputTextureUV = (
					FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
					FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(InputTexture), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV));
				Parameters->PremultOp = static_cast<uint32>(PremultOp);
				Parameters->bInvertSourceAlpha = static_cast<uint32>(bInvertSourceAlpha);
				Parameters->OverrideOutputAlpha = static_cast<uint32>(OverrideOutputAlpha);
				Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

				TShaderMapRef<FCompositePassAlphaTransformShader> PixelShader(GlobalShaderMap);
				FPixelShaderUtils::AddFullscreenPass(
					GraphBuilder,
					GlobalShaderMap,
					RDG_EVENT_NAME("Composite.AlphaTransform (%dx%d)", Output.ViewRect.Width(), Output.ViewRect.Height()),
					PixelShader,
					Parameters,
					Output.ViewRect
				);

				return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
			}
		}
	}
}

UCompositePassAlphaTransform::UCompositePassAlphaTransform(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, PremultOp{ ECompositeAlphaPremultiplication::None }
	, bInvertSourceAlpha{ false }
	, OverrideOutputAlpha{ ECompositeAlphaOverride::None }
{
}

UCompositePassAlphaTransform::~UCompositePassAlphaTransform() = default;

bool UCompositePassAlphaTransform::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::Composite::Private;

	FAlphaTransformPassProxy* Proxy = InFrameAllocator.Create<FAlphaTransformPassProxy>(FPassInputDeclArray{ InputDecl });
	Proxy->PremultOp = PremultOp;
	Proxy->bInvertSourceAlpha = bInvertSourceAlpha;
	Proxy->OverrideOutputAlpha = OverrideOutputAlpha;

	OutProxy = Proxy;
	return true;
}
