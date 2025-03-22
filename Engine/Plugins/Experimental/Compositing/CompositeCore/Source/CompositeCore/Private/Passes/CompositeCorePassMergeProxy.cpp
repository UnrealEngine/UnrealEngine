// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositeCorePassMergeProxy.h"

#include "CompositeCoreSettings.h"

#include "PixelShaderUtils.h"
#include "PostProcess/LensDistortion.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "SystemTextures.h"

DECLARE_GPU_STAT_NAMED(FCompositeCoreMerge, TEXT("CompositeCore.Merge"));

class FCompositeCoreMergeShader : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FCompositeCoreMergeShader);
	SHADER_USE_PARAMETER_STRUCT(FCompositeCoreMergeShader, FGlobalShader);

	class FUseDistortion : SHADER_PERMUTATION_BOOL("USE_DISTORTION");
	using FPermutationDomain = TShaderPermutationDomain<FUseDistortion>;

	BEGIN_SHADER_PARAMETER_STRUCT(FInputPassTextureParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Texture)
		SHADER_PARAMETER_SAMPLER(SamplerState, Sampler)
		SHADER_PARAMETER(uint32, bAlphaIsOpacity)
		SHADER_PARAMETER(uint32, SourceEncoding)
		SHADER_PARAMETER(uint32, DistortionUV)
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input0)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input1)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER_STRUCT(FInputPassTextureParameters, Tex0)
		SHADER_PARAMETER_STRUCT(FInputPassTextureParameters, Tex1)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DistortingDisplacementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, DistortingDisplacementSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UndistortingDisplacementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, UndistortingDisplacementSampler)
		SHADER_PARAMETER(FVector2f, DisplayGamma)
		SHADER_PARAMETER(uint32, MergeOp)
		SHADER_PARAMETER(uint32, OutputEncoding)
		SHADER_PARAMETER(uint32, bFlags)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FCompositeCoreMergeShader, "/Plugin/CompositeCore/Private/CompositeCoreMerge.usf", "MainPS", SF_Pixel);

namespace UE
{
	namespace CompositeCore
	{
		enum class ESourceEncoding : uint32
		{
			Linear = 0,
			Gamma = 1,
			sRGB = 2,
		};

		enum class EDistortionUV
		{
			None = 0,
			Distorted = 1,
			Undistorted = 2
		};

		FCompositeCoreMergeShader::FInputPassTextureParameters GetPassTextureParameters(
			const FScreenPassTexture& InTexture,
			const ECompositeCorePassInput InputType,
			const FSceneViewFamily* Family,
			const ISceneViewExtension::EPostProcessingPass InLocation,
			const bool bUseLensDistortion)
		{
			FCompositeCoreMergeShader::FInputPassTextureParameters Parameters;

			Parameters.Texture = InTexture.Texture;
			Parameters.Sampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
			Parameters.bAlphaIsOpacity = (InputType == ECompositeCorePassInput::CompositeTexture) ? 1 : 0;
			Parameters.SourceEncoding = static_cast<uint32>(ESourceEncoding::Linear);

			// After-tonemap scene color may have encoding manually applied, as opposed to _SRGB textures
			if (InputType == ECompositeCorePassInput::Default && InLocation >= ISceneViewExtension::EPostProcessingPass::Tonemap)
			{
				if ((Family->EngineShowFlags.Tonemapper == 0) || (Family->EngineShowFlags.PostProcessing == 0))
				{
					Parameters.SourceEncoding = static_cast<uint32>(ESourceEncoding::Gamma);
				}
				else if (Family->SceneCaptureSource == SCS_FinalColorLDR)
				{
					Parameters.SourceEncoding = static_cast<uint32>(ESourceEncoding::sRGB);
				}
			}

			EDistortionUV DistortionUV = EDistortionUV::None;

			if (bUseLensDistortion)
			{
				const bool bOutputIsDistorted = !(InLocation == ISceneViewExtension::EPostProcessingPass::SSRInput ||
					InLocation == ISceneViewExtension::EPostProcessingPass::TranslucencyAfterDOF);

				if (bOutputIsDistorted)
				{
					// If output is distorted, we must sample undistorted textures with undistorted UVs
					if (InputType == ECompositeCorePassInput::CompositeRenderPass)
					{
						DistortionUV = EDistortionUV::Undistorted;
					}
				}
				else
				{
					// If output is undistorted, we must sample distorted textures with distorted UVs
					if (InputType == ECompositeCorePassInput::Default || InputType == ECompositeCorePassInput::CompositeTexture)
					{
						DistortionUV = EDistortionUV::Distorted;
					}
				}
			}

			Parameters.DistortionUV = static_cast<uint32>(DistortionUV);

			return Parameters;
		}

		FMergePassProxy::FMergePassProxy(ECompositeCorePassInput Input0, ECompositeCorePassInput Input1)
			: ICompositeCorePassProxy(Input0)
		{
			InputTypes.Add(Input1);
		}

		FScreenPassTexture FMergePassProxy::Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const
		{
			RDG_EVENT_SCOPE_STAT(GraphBuilder, FCompositeCoreMerge, "CompositeCore.Merge");
			RDG_GPU_STAT_SCOPE(GraphBuilder, FCompositeCoreMerge);

			FScreenPassTexture Input0 = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(static_cast<EPostProcessMaterialInput>(0)));
			FScreenPassTexture Input1 = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(static_cast<EPostProcessMaterialInput>(1)));

			FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetFeatureLevel());
			const FSceneViewFamily* Family = InView.Family;

			ESourceEncoding OutputEncoding = ESourceEncoding::Linear;

			// When running after tonemap, we assume that input0 (scene color) has an encoding.
			if (InLocation >= ISceneViewExtension::EPostProcessingPass::Tonemap)
			{
				if ((Family->EngineShowFlags.Tonemapper == 0) || (Family->EngineShowFlags.PostProcessing == 0))
				{
					OutputEncoding = ESourceEncoding::Gamma;
				}
				else if (Family->SceneCaptureSource == SCS_FinalColorLDR)
				{
					OutputEncoding = ESourceEncoding::sRGB;
				}
			}

			FScreenPassRenderTarget Output = Inputs.OverrideOutput;
			if (!Output.IsValid())
			{
				Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input0, InView.GetOverwriteLoadAction(), TEXT("CompositeCoreMergeOutput"));
			}

			const FLensDistortionLUT& LensDistortionLUT = LensDistortion::GetLUTUnsafe(InView);
			const bool bUseLensDistortion = LensDistortionLUT.IsEnabled() && (LensDistortion::GetPassLocationUnsafe(InView) == LensDistortion::EPassLocation::TSR);

			FCompositeCoreMergeShader::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositeCoreMergeShader::FParameters>();
			PassParameters->View = InView.ViewUniformBuffer;
			PassParameters->Input0 = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input0));
			PassParameters->Input1 = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input1));
			PassParameters->Output = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));
			PassParameters->Tex0 = GetPassTextureParameters(Input0, InputTypes[0], Family, InLocation, bUseLensDistortion);
			PassParameters->Tex1 = GetPassTextureParameters(Input1, InputTypes[1], Family, InLocation, bUseLensDistortion);
			if (bUseLensDistortion)
			{
				PassParameters->DistortingDisplacementTexture = LensDistortionLUT.DistortingDisplacementTexture;
				PassParameters->UndistortingDisplacementTexture = LensDistortionLUT.UndistortingDisplacementTexture;
			}
			else
			{
				PassParameters->UndistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
				PassParameters->DistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
			}
			PassParameters->UndistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
			PassParameters->DistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
			PassParameters->DisplayGamma = FVector2f(Family->RenderTarget->GetDisplayGamma(), 1.0f / Family->RenderTarget->GetDisplayGamma());
			PassParameters->MergeOp = static_cast<uint32>(MergeOp);
			PassParameters->OutputEncoding = static_cast<uint32>(OutputEncoding);
			PassParameters->bFlags = static_cast<uint32>(bUnpremulInput1 << 1) | static_cast<uint32>(bOutputSceneColor);
			PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

			FCompositeCoreMergeShader::FPermutationDomain PermutationVector;
			PermutationVector.Set<FCompositeCoreMergeShader::FUseDistortion>(bUseLensDistortion);
			TShaderMapRef<FCompositeCoreMergeShader> PixelShader(GlobalShaderMap, PermutationVector);

			FPixelShaderUtils::AddFullscreenPass(
				GraphBuilder,
				GlobalShaderMap,
				RDG_EVENT_NAME("CompositeCore.Merge (%dx%d) PS",
					Output.ViewRect.Width(), Output.ViewRect.Height()),
				PixelShader,
				PassParameters,
				Output.ViewRect
			);

			return MoveTemp(Output);
		}
	}
}

