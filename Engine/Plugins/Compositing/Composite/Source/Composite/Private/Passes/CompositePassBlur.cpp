// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassBlur.h"

#include "GlobalShader.h"
#include "Math/IntRect.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/AssertionMacros.h"
#include "PixelShaderUtils.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "SceneRenderingAllocator.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "ShaderPermutation.h"
#include "Templates/UnrealTemplate.h"

DECLARE_GPU_STAT_NAMED(FCompositeBlur, TEXT("Composite.Blur"));

class FCompositePassBlurShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassBlurShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassBlurShader, FGlobalShader);

	class FAlphaOnlyDim : SHADER_PERMUTATION_BOOL("ALPHA_ONLY");
	using FPermutationDomain = TShaderPermutationDomain<FAlphaOnlyDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(FVector2f, Dir)
		SHADER_PARAMETER(float, Radius)
		SHADER_PARAMETER(uint32, bInvertedAlpha)
		SHADER_PARAMETER(uint32, ReadEncoding)
		SHADER_PARAMETER(uint32, WriteEncoding)
		SHADER_PARAMETER(uint32, bReconstructInput)
		SHADER_PARAMETER(uint32, bUsePairedTaps)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositePassBlurShader, "/Plugin/Composite/Private/CompositeBlur.usf", "MainPS", SF_Pixel);

namespace UE::Composite::Private
{
	using namespace CompositeCore;

	FPassTexture FCompositePassBlurProxy::Add(
		FRDGBuilder& GraphBuilder,
		const FSceneView& InView,
		const FPassInputArray& Inputs,
		const FPassContext& PassContext) const
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeBlur, "Composite.Blur");

		check(ValidateInputs(Inputs));

		const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
		const FScreenPassTexture& InputTexture = Inputs[0].Texture;

		// Details-panel clamps do not apply to Blueprint/Sequencer or direct render-thread proxies.
		const FIntPoint ClampedRadius(
			FMath::Clamp(Radius.X, 0, UCompositePassBlur::MaxRadius),
			FMath::Clamp(Radius.Y, 0, UCompositePassBlur::MaxRadius));
		const bool bRunVertical = ClampedRadius.Y > 0 || InputTexture.ViewRect.Size() != PassContext.OutputViewRect.Size();
		const bool bRunHorizontal = ClampedRadius.X > 0;

		if (!bRunVertical && !bRunHorizontal)
		{
			if (Inputs.OverrideOutput.IsValid())
			{
				FScreenPassRenderTarget PassThrough = Inputs.OverrideOutput;
				AddDrawTexturePass(GraphBuilder, InView, InputTexture, PassThrough);
				return FPassTexture{ MoveTemp(PassThrough), Metadata };
			}
			return Inputs[0];
		}

		// Bracket only the axes that run. Alpha Only leaves RGB encoded and untouched.
		const EEncoding BracketEncoding = (bFilterInLinearSpace && !bAlphaOnly) ? Metadata.Encoding : EEncoding::Linear;
		// Require floating point, not merely enough bytes per pixel: RGBA16 UNORM also has
		// eight bytes, but still clips HDR and quantizes linear-light shadows.
		const EPixelFormat IntermediateFormat = InputTexture.Texture->Desc.Format == PF_A32B32G32R32F
			? PF_A32B32G32R32F : PF_FloatRGBA;

		FScreenPassRenderTarget Output = Inputs.OverrideOutput;
		if (!Output.IsValid())
		{
			if (InputTexture.Texture->Desc.Format == PF_A32B32G32R32F)
			{
				// The scene-color default can narrow FP32 input even when the intermediate preserves it.
				const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
					PassContext.OutputViewRect.Size(), PF_A32B32G32R32F, FClearValueBinding::Black,
					TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_UAV);
				Output = FScreenPassRenderTarget(
					GraphBuilder.CreateTexture(Desc, TEXT("CompositePassBlurOutput")),
					FIntRect(FIntPoint::ZeroValue, PassContext.OutputViewRect.Size()), InView.GetOverwriteLoadAction());
			}
			else
			{
				Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, InputTexture.Texture->Desc, TEXT("CompositePassBlurOutput"));
			}
		}

		const auto AddAxis = [this, &GraphBuilder, &InView, &Metadata, &ClampedRadius](
			const FScreenPassTexture& Source,
			const FScreenPassRenderTarget& Destination,
			bool bVertical,
			EEncoding ReadEncoding,
			EEncoding WriteEncoding)
		{
			FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetShaderPlatform());
			FCompositePassBlurShader::FPermutationDomain PermutationVector;
			PermutationVector.Set<FCompositePassBlurShader::FAlphaOnlyDim>(bAlphaOnly);

			// Encoded texels must be decoded before any interpolation, including a radius-zero
			// resize. The shader reconstructs between point taps when view sizes differ.
			FRHISamplerState* Sampler = ReadEncoding != EEncoding::Linear
				? TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI()
				: TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

			FCompositePassBlurShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositePassBlurShader::FParameters>();
			Parameters->Input = GetScreenPassTextureInput(Source, Sampler);
			Parameters->SvPositionToInputTextureUV = (
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Destination), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
				FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Source), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV));
			Parameters->Dir = bVertical ? FVector2f(0, 1) : FVector2f(1, 0);
			Parameters->Radius = bVertical ? ClampedRadius.Y : ClampedRadius.X;
			Parameters->bInvertedAlpha = static_cast<uint32>(Metadata.bInvertedAlpha);
			Parameters->ReadEncoding = static_cast<uint32>(ReadEncoding);
			Parameters->WriteEncoding = static_cast<uint32>(WriteEncoding);
			Parameters->bReconstructInput = (ReadEncoding != EEncoding::Linear && Source.ViewRect.Size() != Destination.ViewRect.Size()) ? 1u : 0u;
			const bool bAxisSizeMatches = bVertical
				? Source.ViewRect.Height() == Destination.ViewRect.Height()
				: Source.ViewRect.Width() == Destination.ViewRect.Width();
			Parameters->bUsePairedTaps = (ReadEncoding == EEncoding::Linear && bAxisSizeMatches) ? 1u : 0u;
			Parameters->RenderTargets[0] = Destination.GetRenderTargetBinding();

			TShaderMapRef<FCompositePassBlurShader> PixelShader(GlobalShaderMap, PermutationVector);
			FPixelShaderUtils::AddFullscreenPass(
				GraphBuilder, GlobalShaderMap,
				RDG_EVENT_NAME("Composite.Blur.%s (%dx%d)", bVertical ? TEXT("Vertical") : TEXT("Horizontal"), Destination.ViewRect.Width(), Destination.ViewRect.Height()),
				PixelShader, Parameters, Destination.ViewRect);
		};

		if (bRunVertical && bRunHorizontal)
		{
			// Keep X in source pixels until its blur runs, so both radii use the same units.
			const FIntPoint IntermediateSize(InputTexture.ViewRect.Width(), Output.ViewRect.Height());
			// CreateOutputRenderTarget overwrites the descriptor's format with scene color's.
			// Allocate explicitly so FP32 inputs are actually preserved rather than silently narrowed.
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
				IntermediateSize, IntermediateFormat, FClearValueBinding::Black,
				TexCreate_RenderTargetable | TexCreate_ShaderResource);
			const FScreenPassRenderTarget Intermediate(
				GraphBuilder.CreateTexture(Desc, TEXT("CompositePassBlurIntermediate")),
				FIntRect(FIntPoint::ZeroValue, IntermediateSize), ERenderTargetLoadAction::ENoAction);
			AddAxis(InputTexture, Intermediate, true, BracketEncoding, EEncoding::Linear);
			AddAxis(Intermediate, Output, false, EEncoding::Linear, BracketEncoding);
		}
		else
		{
			// A one-axis blur needs no intermediate and still brackets the entire filter.
			AddAxis(InputTexture, Output, bRunVertical, BracketEncoding, BracketEncoding);
		}

		return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
	}
}

UCompositePassBlur::UCompositePassBlur(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, Method(ECompositePassBlurMethod::Gaussian)
	, RadiusXY(1, 1)
	, bAlphaOnly(false)
	, bFilterInLinearSpace(true)
{
}

UCompositePassBlur::~UCompositePassBlur() = default;

void UCompositePassBlur::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (Radius_DEPRECATED > 0)
	{
		RadiusXY = FIntPoint(Radius_DEPRECATED, Radius_DEPRECATED);
		Radius_DEPRECATED = 0;
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
}

bool UCompositePassBlur::GetIsActive() const
{
	return Super::GetIsActive() && (RadiusXY.X > 0 || RadiusXY.Y > 0);
}

FCompositeCorePassProxy* UCompositePassBlur::GetProxy(
	const UE::CompositeCore::FPassInputDecl& InputDecl,
	FCompositeTraversalContext& InContext,
	FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	using namespace UE::Composite::Private;

	FCompositePassBlurProxy* Proxy = InFrameAllocator.Create<FCompositePassBlurProxy>(UE::CompositeCore::FPassInputDeclArray{ InputDecl });
	Proxy->Radius = RadiusXY;
	Proxy->bAlphaOnly = bAlphaOnly;
	Proxy->bFilterInLinearSpace = bFilterInLinearSpace;

	return Proxy;
}

