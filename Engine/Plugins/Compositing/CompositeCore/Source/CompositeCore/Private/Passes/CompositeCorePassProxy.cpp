// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Passes/CompositeCorePassProxy.h"
#include "ShowFlags/PostProcessShowFlags.h"

#include "CompositeCoreModule.h"
#include "CompositeCoreSceneViewExtension.h"
#include "Passes/CompositeCorePassMergeProxy.h"

#include "FXRenderingUtils.h"
#include "PixelShaderUtils.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIDefinitions.h"
#include "SceneView.h"
#include "PostProcess/LensDistortion.h"
#include "PostProcess/PostProcessMaterialInputs.h"

DECLARE_GPU_STAT_NAMED(FCompositeCoreResolveSRGB, TEXT("CompositeCore.ResolveSRGB"));

class FCompositeCoreResolveSRGBShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositeCoreResolveSRGBShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositeCoreResolveSRGBShader, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(uint32, SourceEncoding)
		SHADER_PARAMETER(uint32, ReconstructionMask)
		SHADER_PARAMETER(FVector2f, DisplayGamma)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositeCoreResolveSRGBShader, "/Plugin/CompositeCore/Private/CompositeCoreResolveSRGB.usf", "MainPS", SF_Pixel);

static TAutoConsoleVariable<int32> CVarCompositeCoreDebugDilationSize(
	TEXT("CompositeCore.Debug.DilationSize"),
	1,
	TEXT("Size of the pixel dilation applied onto the composite custom render pass. 0, 1 & 2 are supported."),
	ECVF_Default);

namespace UE
{
	namespace CompositeCore
	{
		FBuiltInRenderPassOptions::FBuiltInRenderPassOptions()
		{
			DilationSize = CVarCompositeCoreDebugDilationSize.GetValueOnGameThread();
		}

		const FRenderWork& FRenderWork::GetDefault()
		{
			static FRenderWork DefaultRenderWork = []() -> FRenderWork
				{
					FRenderWork RenderWork;
					TArray<const FCompositeCorePassProxy*>& SSRInputWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::SSRInput);
					TArray<const FCompositeCorePassProxy*>& AfterTonemapWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::Tonemap);

					const FPassInputDeclArray PassDeclaredInputs = {
						MakeInternalInput(),
						MakeExternalInput(ResourceId::BuiltInCRP),
					};

					for (TArray<const FCompositeCorePassProxy*>* Passes : { &SSRInputWork, &AfterTonemapWork })
					{
						FMergePassProxy* Merge = RenderWork.FrameAllocator->Create<FMergePassProxy>(PassDeclaredInputs);
						Merge->OutputMode = ECompositeOutputMode::SceneColor;
						Passes->Add(Merge);
					}

					return RenderWork;
				}();

			return DefaultRenderWork;
		}

		FRenderWork::FRenderWork()
			: ExternalInputs{}
			, PreprocessingPasses{}
			, FramePasses{}
			, FrameAllocator{new FSceneRenderingBulkObjectAllocator}
			, MainRenderMode{}
		{ }

		bool FRenderWork::IsEmpty() const
		{
			bool bIsEmpty = true;

			for (const TPair<ResourceId, TArray<const FCompositeCorePassProxy*>>& Pair : PreprocessingPasses)
			{
				bIsEmpty &= Pair.Value.IsEmpty();
			}

			for (const TPair<ISceneViewExtension::EPostProcessingPass, TArray<const FCompositeCorePassProxy*>>& Pair : FramePasses)
			{
				bIsEmpty &= Pair.Value.IsEmpty();
			}

			bIsEmpty &= !MainRenderMode.IsSet();
			bIsEmpty &= SceneCapturesUpdateQueue.IsEmpty();

			return bIsEmpty;
		}

		FPassInputDeclArray GetDefaultInputDeclArray()
		{
			return FPassInputDeclArray{ MakeInternalInput() };
		}

		FPassInputDecl MakeInternalInput(int32 Index, bool bOriginalCopyBeforePasses)
		{
			FPassInputDecl Decl;
			Decl.Set<FPassInternalResourceDesc>({ Index, bOriginalCopyBeforePasses });
			return Decl;
		}

		FPassInputDecl MakeExternalInput(ResourceId Id)
		{
			FPassInputDecl Decl;
			Decl.Set<FPassExternalResourceDesc>({ Id });
			return Decl;
		}

		FPassInputDecl MakePassInput(const FCompositeCorePassProxy* Pass)
		{
			FPassInputDecl Decl;
			Decl.Set<const FCompositeCorePassProxy*>(Pass);
			return Decl;
		}
	}
}

uint32 UE::CompositeCore::GetInputReconstructionMask(FIntPoint InputSize, FIntPoint OutputSize, EEncoding Encoding)
{
	if (Encoding == EEncoding::Linear)
	{
		return 0;
	}

	return (InputSize.X != OutputSize.X ? 1u : 0u) | (InputSize.Y != OutputSize.Y ? 2u : 0u);
}

bool UE::CompositeCore::Private::UsesHardwareSRGBRenderTarget(const FRDGTextureDesc& InDesc)
{
	if (!EnumHasAnyFlags(InDesc.Flags, TexCreate_SRGB))
	{
		return false;
	}

	// Only 8-bit UNORM RGBA/BGRA formats consistently perform hardware sRGB conversion on RTV writes
	// and SRV reads across DXGI, Vulkan, and Metal. Floating-point, 10-bit/16-bit, and integer formats
	// ignore TexCreate_SRGB even when a custom render target sets bForceLinearGamma = false.
	switch (InDesc.Format)
	{
	case PF_B8G8R8A8:
	case PF_R8G8B8A8:
		return true;
	default:
		return false;
	}
}

UE::CompositeCore::FPassTexture UE::CompositeCore::Private::ResolveOutputToSRGBRenderTarget(
	FRDGBuilder& GraphBuilder,
	const FSceneView& InView,
	const FPassTexture& Source,
	const FScreenPassRenderTarget& SRGBTarget)
{
	check(Source.Texture.IsValid() && SRGBTarget.IsValid());

	RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeCoreResolveSRGB, "CompositeCore.ResolveSRGB");

	FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetShaderPlatform());
	FCompositeCoreResolveSRGBShader::FParameters* Parameters = GraphBuilder.AllocParameters<FCompositeCoreResolveSRGBShader::FParameters>();

	const bool bTargetUsesHardwareSRGB = UsesHardwareSRGBRenderTarget(SRGBTarget.Texture->Desc);
	const bool bSourceUsesHardwareSRGB = UsesHardwareSRGBRenderTarget(Source.Texture.Texture->Desc);
	const EEncoding EffectiveEncoding = (bTargetUsesHardwareSRGB && !bSourceUsesHardwareSRGB)
		? Source.Metadata.Encoding
		: EEncoding::Linear;

	Parameters->ReconstructionMask = Source.Metadata.Filter == SF_Point
		? 0u
		: GetInputReconstructionMask(Source.Texture.ViewRect.Size(), SRGBTarget.ViewRect.Size(), EffectiveEncoding);

	FRHISamplerState* Sampler = (Source.Metadata.Filter == SF_Point || Parameters->ReconstructionMask != 0)
		? TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI()
		: TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	float Gamma = 2.2f;
	if (InView.Family != nullptr && InView.Family->RenderTarget != nullptr)
	{
		Gamma = InView.Family->RenderTarget->GetDisplayGamma();
	}

	Parameters->Input = GetScreenPassTextureInput(Source.Texture, Sampler);
	Parameters->SvPositionToInputTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(SRGBTarget), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Source.Texture), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	Parameters->SourceEncoding = static_cast<uint32>(EffectiveEncoding);
	Parameters->DisplayGamma = FVector2f(Gamma, (Gamma > 0.0f) ? (1.0f / Gamma) : 0.0f);
	Parameters->RenderTargets[0] = SRGBTarget.GetRenderTargetBinding();

	TShaderMapRef<FCompositeCoreResolveSRGBShader> PixelShader(GlobalShaderMap);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GlobalShaderMap,
		RDG_EVENT_NAME("CompositeCore.ResolveSRGB (%dx%d)", SRGBTarget.ViewRect.Width(), SRGBTarget.ViewRect.Height()),
		PixelShader,
		Parameters,
		SRGBTarget.ViewRect);

	FResourceMetadata ResolvedMetadata = Source.Metadata;
	if (bTargetUsesHardwareSRGB)
	{
		// Hardware SRV decodes hardware-sRGB textures to linear on read, so downstream consumers must not decode again.
		ResolvedMetadata.Encoding = EEncoding::Linear;
	}
	return FPassTexture{ SRGBTarget, ResolvedMetadata };
}

FRHISamplerState* UE::CompositeCore::FResourceMetadata::GetSamplerState() const
{
	return (Filter == SF_Point)
		? TStaticSamplerState<SF_Point>::GetRHI()
		: TStaticSamplerState<SF_Bilinear>::GetRHI();
}

FCompositeCorePassProxy::FCompositeCorePassProxy(UE::CompositeCore::FPassInputDeclArray InPassDeclaredInputs)
	: PassDeclaredInputs(MoveTemp(InPassDeclaredInputs))
	, PassDeclaredPrimaryOutputOverride()
{ }

UE::CompositeCore::FPassTypeDescriptor FCompositeCorePassProxy::GetTypeDescriptor() const
{
	using namespace UE::CompositeCore;

	// Default implementation: synthesize a descriptor with fallback slot names. Subclasses that
	// need stable slot names or arity constraints should override this with their own descriptor.
	FPassTypeDescriptor Descriptor;
	Descriptor.TypeName = GetTypeName();
	Descriptor.bSupportsVariadicInputs = true;

	const int32 NumInputs = PassDeclaredInputs.Num();
	Descriptor.InputSlotNames.Reserve(NumInputs);
	for (int32 SlotIndex = 0; SlotIndex < NumInputs; ++SlotIndex)
	{
		Descriptor.InputSlotNames.Add(*FString::Printf(TEXT("Input%d"), SlotIndex));
	}

	return Descriptor;
}

void FCompositeCorePassProxy::SetDeclaredInput(int32 InputIndex, UE::CompositeCore::FPassInputDecl InInput)
{
	checkf(PassDeclaredInputs.IsValidIndex(InputIndex),
		TEXT("SetDeclaredInput index %d is out of range [0, %d). Arity is fixed at construction time."),
		InputIndex, PassDeclaredInputs.Num());

	PassDeclaredInputs[InputIndex] = MoveTemp(InInput);
}

FScreenPassRenderTarget FCompositeCorePassProxy::CreateOutputRenderTarget(
	FRDGBuilder& GraphBuilder,
	const FSceneView& InView,
	const FIntRect& OutputViewRect,
	FRDGTextureDesc OutputDesc,
	const TCHAR* InName,
	EPixelFormat Format)
{
	OutputDesc.Format	= Format == PF_Unknown ? GetSceneColorFormatChecked() : Format;
	OutputDesc.NumMips	= 1;
	OutputDesc.Depth	= 1;
	OutputDesc.Flags	= TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_UAV;
	OutputDesc.Extent	= OutputViewRect.Size();

	const FIntRect ZeroBasedViewRect(FIntPoint::ZeroValue, OutputViewRect.Size());
	return FScreenPassRenderTarget(GraphBuilder.CreateTexture(OutputDesc, InName), ZeroBasedViewRect, InView.GetOverwriteLoadAction());
}

EPixelFormat FCompositeCorePassProxy::GetSceneColorFormatChecked(EPixelFormat Fallback)
{
	const EPixelFormat SceneColorFormat = FSceneTexturesConfig::Get().ColorFormat;
	if (SceneColorFormat != PF_Unknown)
	{
		return SceneColorFormat;
	}

	UE_CALL_ONCE([Fallback]()
	{
		UE_LOGF(LogCompositeCore, Warning,
			"FSceneTexturesConfig color format is PF_Unknown; falling back to %ls. "
			"Compositing should not be active on this view.",
			GetPixelFormatString(Fallback));
	});
	return Fallback;
}

bool FCompositeCorePassProxy::ValidateInputs(const UE::CompositeCore::FPassInputArray& Inputs) const
{
	const UE::CompositeCore::FPassTypeDescriptor Descriptor = GetTypeDescriptor();

	// If the pass declares a fixed input count and is not variadic, enforce the count exactly.
	if (Descriptor.FixedInputCount.IsSet() && !Descriptor.bSupportsVariadicInputs)
	{
		return Inputs.Num() == Descriptor.FixedInputCount.GetValue();
	}

	// Otherwise require at least the declared input count, with a minimum of one.
	return Inputs.Num() >= FMath::Max(1, PassDeclaredInputs.Num());
}

UE::CompositeCore::FPassInputArray::FPassInputArray(
	FRDGBuilder& GraphBuilder,
	const FSceneView& InView,
	const FPostProcessMaterialInputs& InPostInputs,
	const ISceneViewExtension::EPostProcessingPass& InLocation)
{
	using namespace UE::CompositeCore;

	Inputs.Reserve(kPostProcessMaterialInputCountMax);

	{
		FPassInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Texture = FScreenPassTexture::CopyFromSlice(GraphBuilder, InPostInputs.GetInput(EPostProcessMaterialInput::SceneColor));
		Input.Metadata.bInvertedAlpha = true;
		Input.Metadata.bPreExposed = true;
		
		// Note: This assumes the lens file is using the "SVE" method, the PPM one isn't engine-registered.
		const FLensDistortionLUT& LensDistortionLUT = LensDistortion::GetLUTUnsafe(InView);
		Input.Metadata.bDistorted = LensDistortionLUT.IsEnabled()
			&& (LensDistortion::GetPassLocationUnsafe(InView) == LensDistortion::EPassLocation::TSR)
			&& InLocation >= ISceneViewExtension::EPostProcessingPass::SSRInput;

		// After-tonemap scene color may have encoding manually applied, as opposed to hardware _SRGB textures
		// (which decode to linear in hardware on SRV reads and stay EEncoding::Linear).
		if (InLocation >= ISceneViewExtension::EPostProcessingPass::Tonemap
			&& (!Input.Texture.IsValid() || !Private::UsesHardwareSRGBRenderTarget(Input.Texture.Texture->Desc)))
		{
			if ((InView.Family->EngineShowFlags.As<FPostProcessShowFlags>().Tonemapper == 0) || (InView.Family->EngineShowFlags.As<FPostProcessShowFlags>().PostProcessing == 0))
			{
				Input.Metadata.Encoding = UE::CompositeCore::EEncoding::Gamma;
			}
			else if (InView.Family->SceneCaptureSource == SCS_FinalColorLDR)
			{
				Input.Metadata.Encoding = UE::CompositeCore::EEncoding::sRGB;
			}
		}
	}

	{
		FPassInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Texture = FScreenPassTexture::CopyFromSlice(GraphBuilder, InPostInputs.GetInput(EPostProcessMaterialInput::SeparateTranslucency));
		Input.Metadata.bInvertedAlpha = true;
	}

	{
		FPassInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Texture = FScreenPassTexture::CopyFromSlice(GraphBuilder, InPostInputs.GetInput(EPostProcessMaterialInput::CombinedBloom));
		Input.Metadata.bInvertedAlpha = true;
	}

	{
		FPassInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Texture = FScreenPassTexture::CopyFromSlice(GraphBuilder, InPostInputs.GetInput(EPostProcessMaterialInput::PostTonemapHDRColor));
		Input.Metadata.bInvertedAlpha = true;
	}

	{
		FPassInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Texture = FScreenPassTexture::CopyFromSlice(GraphBuilder, InPostInputs.GetInput(EPostProcessMaterialInput::Velocity));
	}

	OverrideOutput = InPostInputs.OverrideOutput;
}

FPostProcessMaterialInputs UE::CompositeCore::FPassInputArray::ToPostProcessInputs(FRDGBuilder& GraphBuilder, FSceneTextureShaderParameters SceneTextures) const
{
	using namespace UE::CompositeCore;

	FPostProcessMaterialInputs Result;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const FPassInput& ResolvedInput = Inputs[Index];
		Result.SetInput(static_cast<EPostProcessMaterialInput>(Index), FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, ResolvedInput.Texture));
	}
	Result.SceneTextures = MoveTemp(SceneTextures);

	return Result;
}
