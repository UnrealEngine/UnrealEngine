// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassRenderTargetExtract.h"

#include "Async/TaskGraphInterfaces.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Passes/CompositeCorePassProxy.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "TextureResource.h"

DECLARE_GPU_STAT_NAMED(FCompositeRenderTargetExtract, TEXT("Composite.RenderTargetExtract"));

class FCompositeRenderTargetExtractShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositeRenderTargetExtractShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositeRenderTargetExtractShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(uint32, bInvertAlpha)
		SHADER_PARAMETER(uint32, SourceEncoding)
		SHADER_PARAMETER(FVector2f, DisplayGamma)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositeRenderTargetExtractShader, "/Plugin/Composite/Private/CompositeRenderTargetExtract.usf", "MainPS", SF_Pixel);

namespace UE::Composite::Private
{
	FScreenPassTexture AddRenderTargetExtractPass(
		FRDGBuilder& GraphBuilder,
		const FSceneView& InView,
		const FScreenPassTexture& Input,
		FRHISamplerState* InputSampler,
		bool bInvertAlpha,
		uint32 SourceEncoding,
		FVector2f DisplayGamma,
		const FScreenPassRenderTarget& Output)
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeRenderTargetExtract, "Composite.RenderTargetExtract");

		FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetShaderPlatform());

		FCompositeRenderTargetExtractShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositeRenderTargetExtractShader::FParameters>();
		Parameters->Input = GetScreenPassTextureInput(Input, InputSampler ? InputSampler : TStaticSamplerState<SF_Bilinear>::GetRHI());
		Parameters->SvPositionToInputTextureUV =
			FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
			FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Input), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		Parameters->bInvertAlpha = bInvertAlpha ? 1u : 0u;
		Parameters->SourceEncoding = SourceEncoding;
		Parameters->DisplayGamma = DisplayGamma;
		Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FCompositeRenderTargetExtractShader> PixelShader(GlobalShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GlobalShaderMap,
			RDG_EVENT_NAME("Composite.RenderTargetExtract (%dx%d)", Output.ViewRect.Width(), Output.ViewRect.Height()),
			PixelShader,
			Parameters,
			Output.ViewRect);

		return Output;
	}

	FPassTexture FRenderTargetExtractPassProxy::Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const
	{
		check(ValidateInputs(Inputs));

		const FResourceMetadata& Metadata = Inputs[0].Metadata;
		const FScreenPassTexture& Input = Inputs[0].Texture;

		// --- Side extraction into the user render target (main view only) ---
		if (TargetResource != nullptr && !InView.bIsSceneCapture)
		{
			FRHITexture* TargetRHI = TargetResource->GetRenderTargetTexture();
			if (TargetRHI == nullptr)
			{
				// Some render target resources only expose the shader-resource texture; fall back to it.
				TargetRHI = TargetResource->GetTextureRHI();
			}

			if (TargetRHI != nullptr)
			{
				const FIntPoint TargetExtent = TargetResource->GetSizeXY();

				TRefCountPtr<IPooledRenderTarget> PooledRT = CreateRenderTarget(TargetRHI, TEXT("CompositeRenderTargetExtract"));
				FRDGTextureRef TargetTexture = GraphBuilder.RegisterExternalTexture(PooledRT);

				const FIntRect TargetRect(FIntPoint::ZeroValue, TargetExtent);
				FScreenPassRenderTarget ExtractOutput(FScreenPassTexture(TargetTexture, TargetRect), ERenderTargetLoadAction::ENoAction);

				// Decode to linear using the source encoding (matches the merge pass). When the user opts to
				// preserve the source encoding, force None so the sampled values are written verbatim.
				const uint32 SourceEncoding = bConvertToLinear ? static_cast<uint32>(Metadata.Encoding) : 0u;

				float Gamma = 2.2f;
				if (InView.Family != nullptr && InView.Family->RenderTarget != nullptr)
				{
					Gamma = InView.Family->RenderTarget->GetDisplayGamma();
				}
				const FVector2f DisplayGamma(Gamma, (Gamma > 0.0f) ? (1.0f / Gamma) : 0.0f);

				AddRenderTargetExtractPass(GraphBuilder, InView, Input, Metadata.GetSamplerState(), Metadata.bInvertedAlpha, SourceEncoding, DisplayGamma, ExtractOutput);

				// Optional: converge the asset's resolution to the source on a later game-thread tick.
				if (bMatchSourceResolution)
				{
					const FIntPoint SourceExtent = Input.ViewRect.Size();
					if (SourceExtent.X > 0 && SourceExtent.Y > 0 && SourceExtent != TargetExtent)
					{
						TWeakObjectPtr<UTextureRenderTarget2D> WeakRT = WeakRenderTarget;
						AsyncTask(ENamedThreads::GameThread, [WeakRT, SourceExtent]()
						{
							if (UTextureRenderTarget2D* RT = WeakRT.Get())
							{
								RT->ResizeTarget(SourceExtent.X, SourceExtent.Y);
							}
						});
					}
				}
			}
		}

		// --- Pipeline pass-through: stays transparent to alpha ---
		if (Inputs.OverrideOutput.IsValid())
		{
			// Last pass in the chain owns the bound output; forward the input into it unchanged.
			AddDrawTexturePass(GraphBuilder, InView, Input, Inputs.OverrideOutput);
			return FPassTexture{ Inputs.OverrideOutput, Metadata };
		}

		// Mid-stack: return the input untouched (zero-cost true pass-through).
		return Inputs[0];
	}
}

UCompositePassRenderTargetExtract::UCompositePassRenderTargetExtract(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UCompositePassRenderTargetExtract::~UCompositePassRenderTargetExtract() = default;

bool UCompositePassRenderTargetExtract::GetIsActive() const
{
	return GetIsEnabled() && IsValid(RenderTarget);
}

FCompositeCorePassProxy* UCompositePassRenderTargetExtract::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	using namespace UE::Composite::Private;
	using namespace UE::CompositeCore;

	if (!IsValid(RenderTarget))
	{
		return nullptr;
	}

	// Resolve the render-thread resource on the game thread; captured raw for this frame only.
	FTextureRenderTargetResource* Resource = RenderTarget->GameThread_GetRenderTargetResource();
	if (Resource == nullptr)
	{
		return nullptr;
	}

	FRenderTargetExtractPassProxy* Proxy = InFrameAllocator.Create<FRenderTargetExtractPassProxy>(FPassInputDeclArray{ InputDecl });
	Proxy->TargetResource = Resource;
	Proxy->WeakRenderTarget = RenderTarget;
	Proxy->bMatchSourceResolution = bMatchSourceResolution;
	Proxy->bConvertToLinear = bConvertToLinear;
	return Proxy;
}
