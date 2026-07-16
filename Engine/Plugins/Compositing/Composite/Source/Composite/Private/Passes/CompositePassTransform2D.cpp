// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassTransform2D.h"

#include "Camera/CameraComponent.h"
#include "CompositeActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DDynamic.h"
#include "GenerateMips.h"
#include "Layers/CompositeLayerPlate.h"
#include "MediaTexture.h"
#include "Passes/CompositeCorePassProxy.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScreenPass.h"
#include "SceneView.h"

DECLARE_GPU_STAT_NAMED(FCompositeTransform2D, TEXT("Composite.Transform2D"));

class FCompositePassTransform2DShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositePassTransform2DShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositePassTransform2DShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToOutputViewportUV)
		SHADER_PARAMETER(FScreenTransform, OutputViewportUVToInputTextureUV)
		SHADER_PARAMETER(FVector2f, Pivot)
		SHADER_PARAMETER(FVector2f, ScaleUV)
		SHADER_PARAMETER(float, RotationRadians)
		SHADER_PARAMETER(FVector2f, Translation)
		SHADER_PARAMETER(float, AspectRatio)
		SHADER_PARAMETER(uint32, bCropToFrame)
		SHADER_PARAMETER(uint32, bInvertedAlpha)
		SHADER_PARAMETER(FVector4f, CropInsets)
		SHADER_PARAMETER(FVector4f, CropSoftnessSides)
		SHADER_PARAMETER(uint32, CropFalloff)
		SHADER_PARAMETER(FVector4f, InputUVBilinearBounds)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositePassTransform2DShader, "/Plugin/Composite/Private/CompositeTransform2D.usf", "MainPS", SF_Pixel);


namespace UE::Composite::Private
{
	using namespace CompositeCore;

	FPassTexture FTransform2DPassProxy::Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPassInputArray& Inputs, const FPassContext& PassContext) const
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeTransform2D, "Composite.Transform2D");

		check(ValidateInputs(Inputs));

		const UE::CompositeCore::FResourceMetadata& Metadata = Inputs[0].Metadata;
		const FScreenPassTexture& Input = Inputs[0].Texture;
		FScreenPassRenderTarget Output = Inputs.OverrideOutput;

		// No override output: create an intermediate render target.
		if (!Output.IsValid())
		{
			Output = CreateOutputRenderTarget(GraphBuilder, InView, PassContext.OutputViewRect, Input.Texture->Desc, TEXT("Transform2DCompositePass"));
		}

		// Minification anti-aliasing: the input has no mip chain, so a single bilinear tap
		// undersamples whenever the transform shrinks the image (ScaleUV > 1 = sampling scale
		// up = image smaller on screen) and detailed content shimmers. Copy the input into a
		// mipped texture, generate the chain, and sample it anisotropically — the shader's UV
		// math has valid screen-space derivatives, so the hardware picks the correct mip and
		// filter footprint, including under rotation and non-uniform scale.
		FScreenPassTexture SampledInput = Input;
		FRHISamplerState* InputSampler = Metadata.GetSamplerState();

		// The mip path copies the input into a render-targetable, mipped texture and runs GenerateMips.
		// That requires a format that supports both render-target and mip generation; block-compressed
		// plates (e.g. PF_DXT1/BC*) do not, and attempting it makes the RHI fail texture allocation
		// (invalid size) and fatal. Gate the mip path on those capabilities; otherwise fall back to the
		// plain bilinear sample (no minification AA, but correct and safe).
		const EPixelFormat InputFormat = Input.Texture->Desc.Format;
		const bool bFormatSupportsMipChain = RHIPixelFormatHasCapabilities(
			InputFormat, EPixelFormatCapabilities::RenderTarget | EPixelFormatCapabilities::TextureMipmaps);
		// A degenerate (zero-area) ViewRect would make the mip texture 0-sized and FloorLog2(0) ill-defined,
		// turning the carefully-gated mip path into the very RHI allocation fatal it guards against; require a
		// real rect and otherwise fall through to the plain bilinear sample (correct, just no minification AA).
		const FIntPoint ViewSize = Input.ViewRect.Size();
		const bool bMinifying = bMipFilter
			&& bFormatSupportsMipChain
			&& ViewSize.X > 0 && ViewSize.Y > 0
			&& (ScaleUV.X > 1.0f + UE_KINDA_SMALL_NUMBER || ScaleUV.Y > 1.0f + UE_KINDA_SMALL_NUMBER);
		if (bMinifying)
		{
			// Build the mip chain over the input's ViewRect only, not its full (pooled) extent. The input is
			// commonly a sub-rect of a larger pooled texture whose out-of-ViewRect region holds stale garbage;
			// generating mips over the whole extent folds that garbage into the coarse mips and bleeds it back
			// along the frame edge under minification. Copying just the ViewRect into a tight texture (mip 0 at
			// the origin) keeps every mip level built purely from valid content, and AM_Clamp then edge-extends
			// the true content border rather than a neighbouring texel.
			const uint8 NumMips = static_cast<uint8>(FMath::FloorLog2(static_cast<uint32>(FMath::Max(ViewSize.X, ViewSize.Y))) + 1);
			// No TexCreate_UAV: FGenerateMips auto-detects the raster path, which works for any
			// renderable format (BGRA8 lacks typed-UAV support on some RHIs).
			const FRDGTextureDesc MipChainDesc = FRDGTextureDesc::Create2D(
				ViewSize, Input.Texture->Desc.Format, FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable, NumMips);
			FRDGTextureRef MipChain = GraphBuilder.CreateTexture(MipChainDesc, TEXT("Composite.Transform2D.MipChain"));

			FRHICopyTextureInfo CopyInfo;
			CopyInfo.Size = FIntVector(ViewSize.X, ViewSize.Y, 1);
			CopyInfo.SourcePosition = FIntVector(Input.ViewRect.Min.X, Input.ViewRect.Min.Y, 0);
			AddCopyTexturePass(GraphBuilder, Input.Texture, MipChain, CopyInfo);
			FGenerateMips::Execute(GraphBuilder, InView.GetFeatureLevel(), MipChain, FGenerateMipsParams{ SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp });

			// The content now fills the tight texture from its origin, so the sampled ViewRect is the whole texture.
			SampledInput = FScreenPassTexture(MipChain, FIntRect(FIntPoint::ZeroValue, ViewSize));
			InputSampler = TStaticSamplerState<SF_AnisotropicLinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		}

		FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetShaderPlatform());
		FCompositePassTransform2DShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositePassTransform2DShader::FParameters>();
		Parameters->Input = GetScreenPassTextureInput(SampledInput, InputSampler);
		Parameters->SvPositionToOutputViewportUV = FScreenTransform::ChangeTextureBasisFromTo(
			FScreenPassTextureViewport(Output),
			FScreenTransform::ETextureBasis::TexelPosition,
			FScreenTransform::ETextureBasis::ViewportUV);
		// Map from the sampled texture, not the original input: the minification path copies the ViewRect into a
		// tight mip texture at the origin, so its ViewRect/Extent differ from the pooled input. In the non-mip
		// path SampledInput aliases Input, so this is unchanged there.
		Parameters->OutputViewportUVToInputTextureUV = FScreenTransform::ChangeTextureBasisFromTo(
			FScreenPassTextureViewport(SampledInput),
			FScreenTransform::ETextureBasis::ViewportUV,
			FScreenTransform::ETextureBasis::TextureUV);
		Parameters->ScaleUV = ScaleUV;
		Parameters->Translation = Translation;
		Parameters->RotationRadians = RotationRadians;
		Parameters->Pivot = Pivot;
		Parameters->AspectRatio = AspectRatio;
		Parameters->bCropToFrame = bCropToFrame ? 1u : 0u;
		Parameters->bInvertedAlpha = Metadata.bInvertedAlpha ? 1u : 0u;
		Parameters->CropInsets = CropInsets;
		Parameters->CropSoftnessSides = CropSoftnessSides;
		Parameters->CropFalloff = static_cast<uint32>(CropFalloff);

		// Bilinear-safe UV bounds (half-texel inset of the sampled input's ViewRect). The input is commonly a
		// sub-rect of a larger pooled texture; the shader clamps the sampled UV to this so the frame-edge tap
		// can't bleed neighbouring/garbage texels in (a 1px rim, visible once any non-identity transform runs).
		const FScreenPassTextureViewportParameters InputViewportParams =
			GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(SampledInput));
		Parameters->InputUVBilinearBounds = FVector4f(
			InputViewportParams.UVViewportBilinearMin.X, InputViewportParams.UVViewportBilinearMin.Y,
			InputViewportParams.UVViewportBilinearMax.X, InputViewportParams.UVViewportBilinearMax.Y);

		Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FCompositePassTransform2DShader> PixelShader(GlobalShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GlobalShaderMap,
			RDG_EVENT_NAME("Composite.Transform2D (%dx%d)", Output.ViewRect.Width(), Output.ViewRect.Height()),
			PixelShader,
			Parameters,
			Output.ViewRect
		);

		return UE::CompositeCore::FPassTexture{ MoveTemp(Output), Metadata };
	}
}

UCompositePassTransform2D::UCompositePassTransform2D(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, Translation(FVector2f::ZeroVector)
	, RotationAngle(0.0f)
	, ScaleMode(ECompositePassScaleMode::Automatic)
	, ContainerAspectRatio(16.0f, 9.0f)
	, ContentAspectRatio(16.0f, 9.0f)
	, bScaleSingleAxis(true)
	, UnpadPixels(FIntPoint::ZeroValue)
	, bUniformManualScale(true)
	, UniformManualScale(1.0f)
	, ManualScale(1.0f, 1.0f)
	, bRemoveOverscan(false)
	, Pivot(0.5f, 0.5f)
	, bCropToFrame(true)
	, CropInsets(0.0f, 0.0f, 0.0f, 0.0f)
	, CropSoftnessPerSide(0.0f, 0.0f, 0.0f, 0.0f)
	, CropFalloff(ECompositeCropFalloff::Gaussian)
	, bMipFilter(true)
{
}

void UCompositePassTransform2D::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (CropSoftness_DEPRECATED > 0.0f)
	{
		CropSoftnessPerSide = FVector4f(CropSoftness_DEPRECATED, CropSoftness_DEPRECATED, CropSoftness_DEPRECATED, CropSoftness_DEPRECATED);
		CropSoftness_DEPRECATED = 0.0f;
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
}

#if WITH_EDITOR
namespace
{
	// Clamp a manual scale so its magnitude stays within [MinManualScale, MaxManualScale] while preserving
	// sign (a negative value is a mirror/flip). Matches the gizmo's ClampSignedScale, so a details-panel edit
	// can't produce a 0 — which CalculateScale's SafeDivide would collapse into a blank, hard-to-recover
	// frame — or a scale outside the band the gizmo itself enforces.
	float ClampSignedManualScale(float InValue)
	{
		const float Sign = (InValue < 0.0f) ? -1.0f : 1.0f;
		return Sign * FMath::Clamp(FMath::Abs(InValue),
			UCompositePassTransform2D::MinManualScale, UCompositePassTransform2D::MaxManualScale);
	}
}

void UCompositePassTransform2D::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	// ManualScale (per-axis) is the source of truth for the actual scale. UniformManualScale is a
	// proxy the UI exposes when "Uniform Scale" is on: editing it scales BOTH axes proportionally,
	// preserving any non-uniform aspect, instead of forcing a square scale.
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UCompositePassTransform2D, bUniformManualScale))
	{
		// Toggling on: seed the uniform proxy from the current average so the field shows a sane value.
		// Toggling off leaves ManualScale exactly as-is (no aspect change).
		if (bUniformManualScale)
		{
			UniformManualScale = (ManualScale.X + ManualScale.Y) * 0.5f;
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCompositePassTransform2D, UniformManualScale))
	{
		// Clamp the edited proxy first: a typed 0 becomes +/-MinManualScale rather than scaling both axes to
		// 0. Zeroing them blanks the frame AND strands the proxy — the average becomes 0, so the ratio below
		// can never scale back up. Clamping keeps ManualScale non-zero and always recoverable.
		UniformManualScale = ClampSignedManualScale(UniformManualScale);

		// Editing the uniform proxy rescales the per-axis aspect proportionally about the previous
		// average, so a non-uniform scale stays non-uniform. Re-clamp each axis after the rescale.
		const float PrevAvg = (ManualScale.X + ManualScale.Y) * 0.5f;
		const float Ratio = FMath::IsNearlyZero(PrevAvg) ? 1.0f : (UniformManualScale / PrevAvg);
		ManualScale.X = ClampSignedManualScale(ManualScale.X * Ratio);
		ManualScale.Y = ClampSignedManualScale(ManualScale.Y * Ratio);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCompositePassTransform2D, ManualScale))
	{
		// A typed per-axis 0 would make CalculateScale's SafeDivide collapse that axis; clamp magnitude
		// (preserving sign for flips) so the scale stays in the same [Min, Max] band the gizmo enforces.
		ManualScale.X = ClampSignedManualScale(ManualScale.X);
		ManualScale.Y = ClampSignedManualScale(ManualScale.Y);
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

UCompositePassTransform2D::~UCompositePassTransform2D() = default;

FCompositeCorePassProxy* UCompositePassTransform2D::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	using namespace UE::Composite::Private;

	// Use cached value from GetIsActive() if available, otherwise compute fresh.
	const FVector2f ScaleUV = CachedScaleUV.IsSet() ? CachedScaleUV.GetValue() : CalculateScale();
	CachedScaleUV.Reset();

	FTransform2DPassProxy* Proxy = InFrameAllocator.Create<FTransform2DPassProxy>(FPassInputDeclArray{ InputDecl });
	Proxy->ScaleUV = ScaleUV;
	Proxy->Translation = Translation;
	Proxy->RotationRadians = -FMath::DegreesToRadians(RotationAngle);
	Proxy->Pivot = Pivot;
	Proxy->bCropToFrame = bCropToFrame;
	Proxy->CropInsets = CropInsets;
	Proxy->CropSoftnessSides = CropSoftnessPerSide;
	Proxy->CropFalloff = CropFalloff;
	Proxy->bMipFilter = bMipFilter;

	// Compute aspect ratio for rotation correction.
	Proxy->AspectRatio = CalculatePlateAspectRatio();

	return Proxy;
}

bool UCompositePassTransform2D::GetIsActive() const
{
	CachedScaleUV = CalculateScale();

	const bool bHasScale = !CachedScaleUV.GetValue().Equals(FVector2f::One(), UE_SMALL_NUMBER);
	const bool bHasRotation = !FMath::IsNearlyZero(RotationAngle, UE_SMALL_NUMBER);
	const bool bHasTranslation = !Translation.IsNearlyZero(UE_SMALL_NUMBER);
	// Crop insets and feather are visible even with an identity transform (letterbox / soft vignette).
	const float MaxCropValue = FMath::Max(
		FMath::Max(FMath::Max(CropInsets.X, CropInsets.Y), FMath::Max(CropInsets.Z, CropInsets.W)),
		FMath::Max(FMath::Max(CropSoftnessPerSide.X, CropSoftnessPerSide.Y), FMath::Max(CropSoftnessPerSide.Z, CropSoftnessPerSide.W)));
	const bool bHasCropEffect = bCropToFrame && MaxCropValue > UE_SMALL_NUMBER;

	return GetIsEnabled()
		&& (ScaleMode != ECompositePassScaleMode::None || bRemoveOverscan || bHasRotation || bHasTranslation || bHasCropEffect)
		&& (bHasScale || bHasRotation || bHasTranslation || bHasCropEffect);
}

FVector2f UCompositePassTransform2D::CalculateScale() const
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
	const FIntVector2 TextureSize = (ScaleMode == ECompositePassScaleMode::Automatic || ScaleMode == ECompositePassScaleMode::Unpad)
		? GetPlateTextureSize()
		: FIntVector2::ZeroValue;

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
	{
		// ManualScale (per-axis) is the source of truth. bUniformManualScale only governs how edits
		// are applied (uniformly vs per-axis); it never collapses the stored aspect to a square.
		ScaleUV.X = FMath::SafeDivide(ScaleUV.X, ManualScale.X);
		ScaleUV.Y = FMath::SafeDivide(ScaleUV.Y, ManualScale.Y);
	}
	break;

	default:
		checkNoEntry();
		break;
	};

	if (bRemoveOverscan && CameraComponent && CameraComponent->bCropOverscan)
	{
		ScaleUV *= 1.0f + CameraComponent->Overscan;
	}

	return ScaleUV;
}

void UCompositePassTransform2D::EnsureManualScaleMode()
{
	if (ScaleMode == ECompositePassScaleMode::Manual)
	{
		return;
	}

	// Capture the current effective UV scale, switch to Manual at identity to read the residual
	// multiplier (e.g. overscan), then back out the ManualScale that reproduces the same on-screen
	// scale — so converting to Manual doesn't visibly change anything. Mirrors the gizmo's conversion.
	const FVector2f CurrentScaleUV = CalculateScale();
	ScaleMode = ECompositePassScaleMode::Manual;
	UniformManualScale = 1.0f;
	ManualScale = FVector2f::One();
	const FVector2f ResidualScaleUV = CalculateScale();

	ManualScale = FVector2f(
		FMath::Clamp(FMath::SafeDivide(ResidualScaleUV.X, CurrentScaleUV.X), MinManualScale, MaxManualScale),
		FMath::Clamp(FMath::SafeDivide(ResidualScaleUV.Y, CurrentScaleUV.Y), MinManualScale, MaxManualScale));
	UniformManualScale = (ManualScale.X + ManualScale.Y) * 0.5f;
}

void UCompositePassTransform2D::FlipHorizontal()
{
	Modify();
	EnsureManualScaleMode();
	ManualScale.X = -ManualScale.X;
	// Uniform stays valid only while both axes share a sign; a single-axis flip usually breaks that.
	bUniformManualScale = bUniformManualScale && ((ManualScale.X < 0.0f) == (ManualScale.Y < 0.0f));

#if WITH_EDITOR
	FProperty* Property = FindFProperty<FProperty>(StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositePassTransform2D, ManualScale));
	FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
	PostEditChangeProperty(ChangedEvent);
#endif
}

void UCompositePassTransform2D::FlipVertical()
{
	Modify();
	EnsureManualScaleMode();
	ManualScale.Y = -ManualScale.Y;
	// Uniform stays valid only while both axes share a sign; a single-axis flip usually breaks that.
	bUniformManualScale = bUniformManualScale && ((ManualScale.X < 0.0f) == (ManualScale.Y < 0.0f));

#if WITH_EDITOR
	FProperty* Property = FindFProperty<FProperty>(StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositePassTransform2D, ManualScale));
	FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
	PostEditChangeProperty(ChangedEvent);
#endif
}

float UCompositePassTransform2D::CalculatePlateAspectRatio() const
{
	// Prefer the camera's display aspect, which already folds in the filmback sensor aspect and the
	// anamorphic squeeze (UCameraComponent::AspectRatio == SensorAspectRatio * SqueezeFactor). The raw
	// plate texture pixels don't account for non-square sensors or desqueeze, so using them would skew
	// the rotation correction — making the gizmo overlay and the cropped image diverge under rotation.
	if (const ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>())
	{
		if (const UCameraComponent* CameraComponent = CompositeActor->GetCameraComponent())
		{
			if (CameraComponent->AspectRatio > 0.0f)
			{
				return CameraComponent->AspectRatio;
			}
		}
	}

	// Fallback: no camera available, use the plate texture's pixel aspect.
	const FIntVector2 TextureSize = GetPlateTextureSize();
	return (TextureSize.X > 0 && TextureSize.Y > 0)
		? static_cast<float>(TextureSize.X) / TextureSize.Y
		: 1.0f;
}

FIntVector2 UCompositePassTransform2D::GetPlateTextureSize() const
{
	if (const UCompositeLayerPlate* PlateLayer = GetTypedOuter<UCompositeLayerPlate>())
	{
		if (IsValid(PlateLayer->Texture))
		{
			if (const UMediaTexture* MediaTexture = Cast<UMediaTexture>(PlateLayer->Texture))
			{
				return FIntVector2(MediaTexture->GetWidth(), MediaTexture->GetHeight());
			}
			else if (const UTexture2D* Texture2D = Cast<UTexture2D>(PlateLayer->Texture))
			{
				return FIntVector2(Texture2D->GetSizeX(), Texture2D->GetSizeY());
			}
			else if (const UTexture2DDynamic* Texture2DDynamic = Cast<UTexture2DDynamic>(PlateLayer->Texture))
			{
				return FIntVector2(Texture2DDynamic->SizeX, Texture2DDynamic->SizeY);
			}
			else if (const UTextureRenderTarget2D* RenderTarget2D = Cast<UTextureRenderTarget2D>(PlateLayer->Texture))
			{
				return FIntVector2(RenderTarget2D->SizeX, RenderTarget2D->SizeY);
			}
		}
	}

	return FIntVector2::ZeroValue;
}
