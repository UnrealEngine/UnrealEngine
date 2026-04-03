// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassCenteredScale.h"

#include "Camera/CameraComponent.h"
#include "CompositeActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DDynamic.h"
#include "Layers/CompositeLayerPlate.h"
#include "MediaTexture.h"
#include "Passes/CompositeCorePassProxy.h"
#include "PixelShaderUtils.h"
#include "ScreenPass.h"
#include "SceneView.h"

DECLARE_GPU_STAT_NAMED(FCompositeCenteredScale, TEXT("Composite.CenteredScale"));

class FCompositePassCenteredScaleShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassCenteredScaleShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassCenteredScaleShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToOutputViewportUV)
		SHADER_PARAMETER(FScreenTransform, OutputViewportUVToInputTextureUV)
		SHADER_PARAMETER(FVector2f, ScaleUV)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositePassCenteredScaleShader, "/Plugin/Composite/Private/CompositeCenteredScale.usf", "MainPS", SF_Pixel);


namespace UE
{
	namespace CompositeCore
	{
		class FCenteredScalePassProxy : public FCompositeCorePassProxy
		{
		public:
			IMPLEMENT_COMPOSITE_PASS(FCenteredScalePassProxy);

			using FCompositeCorePassProxy::FCompositeCorePassProxy;

			FPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const override
			{
				RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeCenteredScale, "Composite.CenteredScale");

				check(ValidateInputs(Inputs));

				const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
				const FScreenPassTexture& Input = Inputs[0].Texture;
				FScreenPassRenderTarget Output = Inputs.OverrideOutput;

				// If the override output is provided, it means that this is the last pass in post processing.
				if (!Output.IsValid())
				{
					Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, Input.Texture->Desc, TEXT("CenteredScaleCompositePass"));
				}

				FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
				FCompositePassCenteredScaleShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositePassCenteredScaleShader::FParameters>();
				FRHISamplerState* InputSampler = Metadata.GetSamplerState();
				Parameters->Input = GetScreenPassTextureInput(Input, InputSampler);
				Parameters->SvPositionToOutputViewportUV = FScreenTransform::ChangeTextureBasisFromTo(
					FScreenPassTextureViewport(Output),
					FScreenTransform::ETextureBasis::TexelPosition,
					FScreenTransform::ETextureBasis::ViewportUV);
				Parameters->OutputViewportUVToInputTextureUV = FScreenTransform::ChangeTextureBasisFromTo(
					FScreenPassTextureViewport(Input),
					FScreenTransform::ETextureBasis::ViewportUV,
					FScreenTransform::ETextureBasis::TextureUV);
				Parameters->ScaleUV = ScaleUV;
				Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

				TShaderMapRef<FCompositePassCenteredScaleShader> PixelShader(GlobalShaderMap);
				FPixelShaderUtils::AddFullscreenPass(
					GraphBuilder,
					GlobalShaderMap,
					RDG_EVENT_NAME("Composite.CenteredScale (%dx%d)", Output.ViewRect.Width(), Output.ViewRect.Height()),
					PixelShader,
					Parameters,
					Output.ViewRect
				);

				return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
			}

			FVector2f ScaleUV = FVector2f::One();
		};
	}
}

UCompositePassCenteredScale::UCompositePassCenteredScale(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, ScaleMode(ECompositePassScaleMode::Automatic)
	, ContainerAspectRatio(16.0f, 9.0f)
	, ContentAspectRatio(16.0f, 9.0f)
	, bScaleSingleAxis(true)
	, UnpadPixels(FIntPoint::ZeroValue)
	, ManualScale(1.0f, 1.0f)
	, OverscanUncropMode(ECompositePassOverscanUncropMode::Automatic)
	, Overscan(0.0f)
{
}

UCompositePassCenteredScale::~UCompositePassCenteredScale() = default;

FCompositeCorePassProxy* UCompositePassCenteredScale::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	using namespace UE::CompositeCore;

	// Use cached value from GetIsActive() if available, otherwise compute fresh.
	const FVector2f ScaleUV = CachedScaleUV.IsSet() ? CachedScaleUV.GetValue() : CalculateScale();
	CachedScaleUV.Reset();

	FCenteredScalePassProxy* Proxy = InFrameAllocator.Create<FCenteredScalePassProxy>(FPassInputDeclArray{ InputDecl });
	Proxy->ScaleUV = ScaleUV;

	return Proxy;
}

bool UCompositePassCenteredScale::GetIsActive() const
{
	CachedScaleUV = CalculateScale();

	return GetIsEnabled()
		&& (ScaleMode != ECompositePassScaleMode::None || OverscanUncropMode != ECompositePassOverscanUncropMode::None)
		&& !CachedScaleUV.GetValue().Equals(FVector2f::One(), UE_SMALL_NUMBER);
}

FVector2f UCompositePassCenteredScale::CalculateScale() const
{
	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	UCameraComponent* CameraComponent = nullptr;

	if (CompositeActor)
	{
		CameraComponent = CompositeActor->GetCameraComponent();
	}

	FVector2f ScaleUV = FVector2f::One();

	auto ApplyAspectRatioScaleFn = [this, &ScaleUV](float ContainerAR, float ContentAR)
		{
			if (ContainerAR > ContentAR)
			{
				const float Factor = (ContainerAR != 0.0f) ? ContentAR / ContainerAR : 0.0f;

				ScaleUV *= FVector2f(Factor, bScaleSingleAxis ? 1.0f : Factor);
			}
			else if (ContainerAR < ContentAR)
			{
				const float Factor = (ContentAR != 0.0f) ? ContainerAR / ContentAR : 0.0f;

				ScaleUV *= FVector2f(bScaleSingleAxis ? 1.0f : Factor, Factor);
			}
		};

	// Fetch plate texture dimensions (used by Automatic and Unpad modes).
	FIntVector2 TextureSize = FIntVector2::ZeroValue;

	if (ScaleMode == ECompositePassScaleMode::Automatic || ScaleMode == ECompositePassScaleMode::Unpad)
	{
		if (UCompositeLayerPlate* PlateLayer = GetTypedOuter<UCompositeLayerPlate>())
		{
			if (IsValid(PlateLayer->Texture))
			{
				if (const UMediaTexture* MediaTexture = Cast<UMediaTexture>(PlateLayer->Texture))
				{
					TextureSize = FIntVector2(MediaTexture->GetWidth(), MediaTexture->GetHeight());
				}
				else if (const UTexture2D* Texture2D = Cast<UTexture2D>(PlateLayer->Texture))
				{
					TextureSize = FIntVector2(Texture2D->GetSizeX(), Texture2D->GetSizeY());
				}
				else if (const UTexture2DDynamic* Texture2DDynamic = Cast<UTexture2DDynamic>(PlateLayer->Texture))
				{
					TextureSize = FIntVector2(Texture2DDynamic->SizeX, Texture2DDynamic->SizeY);
				}
				else if (const UTextureRenderTarget2D* RenderTarget2D = Cast<UTextureRenderTarget2D>(PlateLayer->Texture))
				{
					TextureSize = FIntVector2(RenderTarget2D->SizeX, RenderTarget2D->SizeY);
				}
			}
		}
	}

	switch (ScaleMode)
	{
	case ECompositePassScaleMode::None:
		break;
	case ECompositePassScaleMode::Automatic:
	{
		if (TextureSize.X > 0 && TextureSize.Y > 0)
		{
			const float ContainerAR = FMath::SafeDivide(TextureSize.X, static_cast<float>(TextureSize.Y));
			const float ContentAR = CameraComponent ? CameraComponent->AspectRatio : ContainerAR;

			ApplyAspectRatioScaleFn(ContainerAR, ContentAR);
		}
	}
	break;
	case ECompositePassScaleMode::AspectRatio:
	{
		const float ContainerAR = FMath::SafeDivide(ContainerAspectRatio.X, ContainerAspectRatio.Y);
		const float ContentAR = FMath::SafeDivide(ContentAspectRatio.X, ContentAspectRatio.Y);

		ApplyAspectRatioScaleFn(ContainerAR, ContentAR);
	}
	break;
	case ECompositePassScaleMode::Unpad:
	{
		if (TextureSize.X > 2 * UnpadPixels.X && TextureSize.X > 0)
		{
			ScaleUV.X *= static_cast<float>(TextureSize.X - 2 * UnpadPixels.X) / TextureSize.X;
		}
		if (TextureSize.Y > 2 * UnpadPixels.Y && TextureSize.Y > 0)
		{
			ScaleUV.Y *= static_cast<float>(TextureSize.Y - 2 * UnpadPixels.Y) / TextureSize.Y;
		}
	}
	break;
	case ECompositePassScaleMode::Manual:
		ScaleUV.X = FMath::SafeDivide(ScaleUV.X, ManualScale.X);
		ScaleUV.Y = FMath::SafeDivide(ScaleUV.Y, ManualScale.Y);
		break;

	default:
		checkNoEntry();
		break;
	};

	switch (OverscanUncropMode)
	{
	case ECompositePassOverscanUncropMode::None:
		break;
	case ECompositePassOverscanUncropMode::Automatic:
		if (CameraComponent)
		{
			ScaleUV *= 1.0f + CameraComponent->Overscan;
		}
		break;
	case ECompositePassOverscanUncropMode::Manual:
		ScaleUV *= 1.0f + Overscan;
		break;

	default:
		checkNoEntry();
		break;
	}

	return ScaleUV;
}
