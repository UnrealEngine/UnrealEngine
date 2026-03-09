// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassMasking.h"
#include "Passes/CompositeCorePassProxy.h"

#include "Engine/Texture.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"

DECLARE_GPU_STAT_NAMED(FCompositeMasking, TEXT("Composite.Masking"));

class FCompositePassMaskingShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassMaskingShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassMaskingShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FInputPassTextureParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Texture)
		SHADER_PARAMETER_SAMPLER(SamplerState, Sampler)
		SHADER_PARAMETER(uint32, bInvertedAlpha)
		SHADER_PARAMETER(uint32, SourceEncoding)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FInputPassTextureParameters, Input)
		SHADER_PARAMETER_STRUCT(FInputPassTextureParameters, Mask)
		SHADER_PARAMETER(uint32, MaskSourceChannel)
		SHADER_PARAMETER(uint32, bUnpremult)
		SHADER_PARAMETER(uint32, bInvert)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(FScreenTransform, SvPositionToMaskTextureUV)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositePassMaskingShader, "/Plugin/Composite/Private/CompositeMasking.usf", "MainPS", SF_Pixel);


namespace UE
{
	namespace Composite
	{
		using namespace CompositeCore;

		class FMaskingPassProxy : public FCompositeCorePassProxy
		{
		public:
			IMPLEMENT_COMPOSITE_PASS(FMaskingPassProxy);

			using FCompositeCorePassProxy::FCompositeCorePassProxy;

			FCompositePassMaskingShader::FInputPassTextureParameters GetPassTextureParameters(const UE::CompositeCore::FPassInput& Input) const
			{
				FCompositePassMaskingShader::FInputPassTextureParameters Parameters;
				Parameters.Texture = Input.Texture.Texture;
				Parameters.Sampler = Input.Metadata.GetSamplerState();
				Parameters.bInvertedAlpha = static_cast<uint32>(Input.Metadata.bInvertedAlpha);
				Parameters.SourceEncoding = static_cast<uint32>(Input.Metadata.Encoding);

				return Parameters;
			}

			FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeMasking, "Composite.Masking");

				check(ValidateInputs(Inputs));

				const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
				const FScreenPassTexture& InputTexture = Inputs[0].Texture;
				FScreenPassRenderTarget Output = Inputs.OverrideOutput;

				// If the override output is provided, it means that this is the last pass in post processing.
				if (!Output.IsValid())
				{
					Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, InputTexture.Texture->Desc, TEXT("MaskingCompositePass"));
				}

				FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
				FCompositePassMaskingShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositePassMaskingShader::FParameters>();
				Parameters->Input = GetPassTextureParameters(Inputs[0]);
				Parameters->Mask = GetPassTextureParameters(Inputs[1]);
				Parameters->MaskSourceChannel = MaskSourceChannel;
				Parameters->bUnpremult = static_cast<uint32>(bUnpremult);
				Parameters->bInvert = static_cast<uint32>(bInvert);
				Parameters->SvPositionToInputTextureUV = (
					FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
					FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Inputs[0].Texture), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV));
				Parameters->SvPositionToMaskTextureUV = (
					FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
					FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Inputs[1].Texture), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV));
				Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

				TShaderMapRef<FCompositePassMaskingShader> PixelShader(GlobalShaderMap);
				FPixelShaderUtils::AddFullscreenPass(
					GraphBuilder,
					GlobalShaderMap,
					RDG_EVENT_NAME("Composite.Masking (%dx%d)", Output.ViewRect.Width(), Output.ViewRect.Height()),
					PixelShader,
					Parameters,
					Output.ViewRect
				);

				return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
			}

			uint32 MaskSourceChannel = 0;
			bool bUnpremult = true;
			bool bInvert = false;
		};
	}
}

UCompositePassMasking::UCompositePassMasking(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, MaskTexture{}
	, MaskSource{ ECompositeColorChannel::Red }
	, bUnpremult{ true }
	, bInvert{ false }
{
}

UCompositePassMasking::~UCompositePassMasking() = default;

bool UCompositePassMasking::IsActive() const
{
	return IsEnabled() && IsValid(MaskTexture);
}

bool UCompositePassMasking::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::Composite;
	const bool bValidTexture = IsValid(MaskTexture);

	if (ensureMsgf(bValidTexture, TEXT("Texture is expected to be valid for active pass.")))
	{
		UE::CompositeCore::FResourceMetadata MaskMetadata = { .DebugName = TEXT("MaskTexture") };
		MaskMetadata.Filter = (MaskTexture->Filter == TF_Nearest) ? SF_Point : SF_Bilinear;

		ResourceId TextureId = InContext.FindOrCreateExternalTexture(MaskTexture, MaskMetadata);

		FPassInputDecl MaskingTextureInput;
		MaskingTextureInput.Set<FPassExternalResourceDesc>({ TextureId });

		FPassInputDeclArray Inputs = { InputDecl, MaskingTextureInput };
		FMaskingPassProxy* Proxy = InFrameAllocator.Create<FMaskingPassProxy>(Inputs);
		Proxy->MaskSourceChannel = static_cast<uint32>(MaskSource);
		Proxy->bUnpremult = bUnpremult;
		Proxy->bInvert = bInvert;

		OutProxy = Proxy;
	}

	return bValidTexture;
}
