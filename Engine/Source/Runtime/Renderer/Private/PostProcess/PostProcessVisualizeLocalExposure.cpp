// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessVisualizeLocalExposure.h"
#include "PostProcess/PostProcessTonemap.h"
#include "PostProcess/PostProcessLocalExposure.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RenderBroker.h"
#include "SceneRendering.h"
#include "Visualization/LocalExposureVisualization.h"
#include "Visualization/RenderTargetViewModeCompositor.h"

class FVisualizeLocalExposurePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FVisualizeLocalExposurePS);
	SHADER_USE_PARAMETER_STRUCT(FVisualizeLocalExposurePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FEyeAdaptationParameters, EyeAdaptation)
		SHADER_PARAMETER_STRUCT(FLocalExposureParameters, LocalExposure)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
		SHADER_PARAMETER(FVector2f, InputUVClampMin)
		SHADER_PARAMETER(FVector2f, InputUVClampMax)
		SHADER_PARAMETER(FVector2f, InputToOutputScale)

		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, HDRSceneColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTexture)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, LumBilateralGrid)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BlurredLogLum)

		SHADER_PARAMETER(FScreenTransform, ColorToExposureFusion)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, ExposureFusion)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ExposureFusionTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ExposuresTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, WeightsTexture)

		SHADER_PARAMETER(float, FilmSlope)
		SHADER_PARAMETER(float, FilmToe)
		SHADER_PARAMETER(float, FilmShoulder)
		SHADER_PARAMETER(float, FilmBlackClip)
		SHADER_PARAMETER(float, FilmWhiteClip)

		SHADER_PARAMETER_SAMPLER(SamplerState, BilinearClampSampler)

		SHADER_PARAMETER(uint32, DebugMode)

		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	class FExposureFusion : SHADER_PERMUTATION_BOOL("EXPOSURE_FUSION");

	using FPermutationDomain = TShaderPermutationDomain<FExposureFusion>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FVisualizeLocalExposurePS, "/Engine/Private/PostProcessVisualizeLocalExposure.usf", "MainPS", SF_Pixel);

#if UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::LocalExposure
{
	namespace
	{
		/** VISUALIZE_LOCAL_EXPOSURE_MODE_* in PostProcessVisualizeLocalExposure.usf. */
		enum class EVisualizeMode : uint32
		{
			Exposure = 1,
			Thresholds = 2,
			BaseLuminance = 3,
			DetailLuminance = 4,
			GridValidity = 5,
			FusionBase = 6,
			FusionShadows = 7,
			FusionHighlights = 8,
			FusionWeights = 9,
		};

		enum class EMethod : uint8
		{
			Any,
			BilateralGrid,
			Fusion,
		};

		struct FModeEndpoint
		{
			const FLazyName& Name;
			EVisualizeMode Mode;
			EMethod Method;
			/** The encoding of the output; unset for modes drawn over scene color, which are in its encoding. */
			TOptional<EDisplayColorEncoding> Encoding;
			FText Description;
		};

		TConstArrayView<FModeEndpoint> GetModeEndpoints()
		{
			static const FModeEndpoint ModeEndpoints[] =
			{
				{ ExposureEndpoint, EVisualizeMode::Exposure, EMethod::Any, EDisplayColorEncoding::DisplayGamma, INVTEXT(
					"The view's local exposure scale, log2 / 2 in green where it darkens and in red where it brightens, at the resolution of the\n"
					"post processing chain's scene color.\n"
					"Color: the format of scene color, display gamma; alpha is 1.\n"
					"Data: the encoding, and the highlight and shadow contrast scales in effect: the view's settings times their contrast curves.") },
				{ ThresholdsEndpoint, EVisualizeMode::Thresholds, EMethod::Any, {}, INVTEXT(
					"The post processing chain's scene color after the tonemapper, at its resolution, striped green where the local exposure's base\n"
					"luminance is above the highlight threshold, and red where it's below the shadow threshold. The stripes are diagonal and repeat\n"
					"every 32 output pixels horizontally, whatever the request's scale.\n"
					"Color: the format of scene color, display-referred, in the encoding reported in the data; alpha is 1.\n"
					"Data: the encoding, and the highlight and shadow thresholds of the view's local exposure settings.") },
				{ BaseLuminanceEndpoint, EVisualizeMode::BaseLuminance, EMethod::BilateralGrid, EDisplayColorEncoding::Linear, INVTEXT(
					"Only with the bilateral grid local exposure method: the exposed base luminance after the thresholds and contrast scales are\n"
					"applied, middle grey at 0.18 times the middle grey exposure compensation, at the resolution of the post processing chain's\n"
					"scene color. Not tonemapped.\n"
					"Color: PF_FloatRGBA, linear, the luminance in RGB; alpha is 1.\n"
					"Data: the encoding, Linear.") },
				{ DetailLuminanceEndpoint, EVisualizeMode::DetailLuminance, EMethod::BilateralGrid, EDisplayColorEncoding::Linear, INVTEXT(
					"Only with the bilateral grid local exposure method: the detail luminance after the detail strength is applied, as the factor\n"
					"over the base luminance (1 is no detail), at the resolution of the post processing chain's scene color. Not tonemapped.\n"
					"Color: PF_FloatRGBA, linear, the factor in RGB; alpha is 1.\n"
					"Data: the encoding, Linear.") },
				{ GridValidityEndpoint, EVisualizeMode::GridValidity, EMethod::BilateralGrid, {}, INVTEXT(
					"Only with the bilateral grid local exposure method: the post processing chain's scene color after the tonemapper, at its\n"
					"resolution, tinted green where the bilateral grid has data for the pixel's luminance, and red where it hasn't.\n"
					"Color: the format of scene color, display-referred, in the encoding reported in the data; alpha is 1.\n"
					"Data: the encoding.") },
				{ FusionBaseEndpoint, EVisualizeMode::FusionBase, EMethod::Fusion, EDisplayColorEncoding::DisplayGamma, INVTEXT(
					"Only with the exposure fusion local exposure method: the base exposure's luminance through the exposure fusion tonemap curve,\n"
					"at the resolution of the post processing chain's scene color.\n"
					"Color: the format of scene color, display gamma, the luminance in RGB; alpha is 1.\n"
					"Data: the encoding.") },
				{ FusionShadowsEndpoint, EVisualizeMode::FusionShadows, EMethod::Fusion, EDisplayColorEncoding::DisplayGamma, INVTEXT(
					"Only with the exposure fusion local exposure method: the shadows exposure's luminance through the exposure fusion tonemap\n"
					"curve, at the resolution of the post processing chain's scene color.\n"
					"Color: the format of scene color, display gamma, the luminance in RGB; alpha is 1.\n"
					"Data: the encoding.") },
				{ FusionHighlightsEndpoint, EVisualizeMode::FusionHighlights, EMethod::Fusion, EDisplayColorEncoding::DisplayGamma, INVTEXT(
					"Only with the exposure fusion local exposure method: the highlights exposure's luminance through the exposure fusion tonemap\n"
					"curve, at the resolution of the post processing chain's scene color.\n"
					"Color: the format of scene color, display gamma, the luminance in RGB; alpha is 1.\n"
					"Data: the encoding.") },
				{ FusionWeightsEndpoint, EVisualizeMode::FusionWeights, EMethod::Fusion, EDisplayColorEncoding::DisplayGamma, INVTEXT(
					"Only with the exposure fusion local exposure method: the blend weights of the shadows (red), highlights (green) and base (blue)\n"
					"exposures, 0 to 1, at the resolution of the post processing chain's scene color.\n"
					"Color: the format of scene color, display gamma; alpha is 1.\n"
					"Data: the encoding.") },
			};
			return ModeEndpoints;
		}

		FInstancedStruct MakeResponseData(const FModeEndpoint& Endpoint, const FViewInfo& View, const FVisualizeLocalExposureInputs& Inputs)
		{
			const EDisplayColorEncoding Encoding = Endpoint.Encoding.Get(Inputs.SceneColorEncoding);
			if (Endpoint.Mode == EVisualizeMode::Exposure)
			{
				FLocalExposureExposureResponseData Data;
				Data.Encoding = Encoding;
				Data.HighlightContrastScale = Inputs.LocalExposureParameters->HighlightContrastScale;
				Data.ShadowContrastScale = Inputs.LocalExposureParameters->ShadowContrastScale;
				if (View.FinalPostProcessSettings.LocalExposureMethod == ELocalExposureMethod::Fusion)
				{
					// Undo GetLocalExposureParameters' conversion to exposure fusion factors: highlights 2^-Lerp(6, 0, Scale), shadows 2^Lerp(6, 0, Scale).
					Data.HighlightContrastScale = 1.0f + FMath::Log2(Data.HighlightContrastScale) / 6.0f;
					Data.ShadowContrastScale = 1.0f - FMath::Log2(Data.ShadowContrastScale) / 6.0f;
				}
				return FInstancedStruct::Make(Data);
			}
			if (Endpoint.Mode == EVisualizeMode::Thresholds)
			{
				FLocalExposureThresholdsResponseData Data;
				Data.Encoding = Encoding;
				Data.HighlightThreshold = Inputs.LocalExposureParameters->HighlightThreshold;
				Data.ShadowThreshold = Inputs.LocalExposureParameters->ShadowThreshold;
				return FInstancedStruct::Make(Data);
			}
			FLocalExposureVisualizationResponseData Data;
			Data.Encoding = Encoding;
			return FInstancedStruct::Make(Data);
		}

		/** Draws the region of the view that Mapping maps into its output, at the output's resolution. */
		void AddVisualizePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeLocalExposureInputs& Inputs, FRDGTextureRef HDRSceneColor, const FModeEndpoint& Endpoint,
			const Requests::FOutputTextureMapping& Mapping)
		{
			const FScreenPassRenderTarget& Output = Mapping.Output;
			const FScreenPassTextureViewport InputViewport(Inputs.SceneColor);
			const FScreenPassTextureViewport OutputViewport(Output);

			const FPostProcessSettings& Settings = View.FinalPostProcessSettings;

			FVisualizeLocalExposurePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FVisualizeLocalExposurePS::FParameters>();
			PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->EyeAdaptation = *Inputs.EyeAdaptationParameters;
			PassParameters->LocalExposure = *Inputs.LocalExposureParameters;
			PassParameters->Input = GetScreenPassTextureViewportParameters(InputViewport);
			PassParameters->Output = GetScreenPassTextureViewportParameters(OutputViewport);
			const FScreenPassTextureViewportParameters DrawnInput = GetScreenPassTextureViewportParameters(Mapping.Input);
			PassParameters->InputUVClampMin = DrawnInput.UVViewportBilinearMin;
			PassParameters->InputUVClampMax = DrawnInput.UVViewportBilinearMax;
			PassParameters->InputToOutputScale = FVector2f(OutputViewport.Rect.Size()) / FVector2f(Mapping.Input.Rect.Size());
			PassParameters->HDRSceneColorTexture = HDRSceneColor;
			PassParameters->SceneColorTexture = Inputs.SceneColor.Texture;
			PassParameters->EyeAdaptationBuffer = GraphBuilder.CreateSRV(Inputs.EyeAdaptationBuffer);
			PassParameters->LumBilateralGrid = Inputs.LumBilateralGridTexture;
			PassParameters->BlurredLogLum = Inputs.BlurredLumTexture;

			if (Inputs.ExposureFusionData != nullptr)
			{
				const FScreenPassTextureViewport ExposureFusionViewport(Inputs.ExposureFusionData->Result);
				PassParameters->ColorToExposureFusion = FScreenTransform::ChangeTextureUVCoordinateFromTo(InputViewport, ExposureFusionViewport);
				PassParameters->ExposureFusion = GetScreenPassTextureViewportParameters(ExposureFusionViewport);
				PassParameters->ExposureFusionTexture = Inputs.ExposureFusionData->Result.Texture;
				PassParameters->ExposuresTexture = Inputs.ExposureFusionData->Exposures.Texture;
				PassParameters->WeightsTexture = Inputs.ExposureFusionData->Weights.Texture;
			}

			PassParameters->FilmSlope = Settings.FilmSlope;
			PassParameters->FilmToe = Settings.FilmToe;
			PassParameters->FilmShoulder = Settings.FilmShoulder;
			PassParameters->FilmBlackClip = Settings.FilmBlackClip;
			PassParameters->FilmWhiteClip = Settings.FilmWhiteClip;

			PassParameters->BilinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			PassParameters->DebugMode = uint32(Endpoint.Mode);

			FVisualizeLocalExposurePS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FVisualizeLocalExposurePS::FExposureFusion>(Inputs.ExposureFusionData != nullptr);
			TShaderRef<FVisualizeLocalExposurePS> PixelShader = View.ShaderMap->GetShader<FVisualizeLocalExposurePS>(PermutationVector);

			AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("%s %dx%d", *Endpoint.Name.Resolve().ToString(), OutputViewport.Rect.Width(), OutputViewport.Rect.Height()),
				View, OutputViewport, Mapping.Input, PixelShader, PassParameters);
		}
	}

	bool IsVisualizationRequested(const FViewInfo& View)
	{
		return Requests::FBroker::Get(View).HasRequestForEndpointStartingWith(TEXT("PostProcess.LocalExposure."));
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeLocalExposureInputs& Inputs)
	{
		using namespace UE::Renderer::Requests;

		// The view's method setting decides what's offered, rather than the passes that ran, so requests for the method's endpoints get a
		// reason when local exposure didn't run.
		const bool bFusion = View.FinalPostProcessSettings.LocalExposureMethod == ELocalExposureMethod::Fusion;
		const bool bAvailable = Inputs.HDRSceneColor.IsValid() && (bFusion ? Inputs.ExposureFusionData != nullptr : Inputs.LumBilateralGridTexture != nullptr);

		FBroker& Broker = FBroker::Get(View);
		FScreenPassTexture HDRSceneColor;
		for (const FModeEndpoint& Endpoint : GetModeEndpoints())
		{
			if (Endpoint.Method != EMethod::Any && (Endpoint.Method == EMethod::Fusion) != bFusion)
			{
				continue;
			}

			const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, {
				.EndpointName = Endpoint.Name,
				.PrimaryOutput = VisualizationEndpointOutput,
				.Description = Endpoint.Description });
			if (Requests.IsEmpty())
			{
				continue;
			}

			if (!bAvailable)
			{
				for (const FRequest* Request : Requests)
				{
					Broker.Fail(*Request, EResultCode::Unavailable, NSLOCTEXT("LocalExposure", "Unavailable", "The view's post processing doesn't run local exposure."));
				}
				continue;
			}

			if (!HDRSceneColor.IsValid())
			{
				HDRSceneColor = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.HDRSceneColor);
			}

			// Drawn per request straight into its region and scale, e.g. overview tiles at a fraction of the view's resolution.
			FRDGTextureDesc OutputDesc = Inputs.SceneColor.Texture->Desc;
			OutputDesc.Reset();
			OutputDesc.Flags |= TexCreate_ShaderResource;
			if (Endpoint.Encoding == EDisplayColorEncoding::Linear)
			{
				// Linear luminance exceeds 1.
				OutputDesc.Format = PF_FloatRGBA;
				OutputDesc.Flags &= ~TexCreate_SRGB;
			}
			const FInstancedStruct Data = MakeResponseData(Endpoint, View, Inputs);
			for (const FRequest* Request : Requests)
			{
				FOutputTextureMapping Mapping;
				if (!Broker.MapOutputTexture(GraphBuilder, *Request, VisualizationEndpointOutput, FScreenPassTextureViewport(Inputs.SceneColor), OutputDesc, Mapping))
				{
					continue;
				}
				AddVisualizePass(GraphBuilder, View, Inputs, HDRSceneColor.Texture, Endpoint, Mapping);

				FResponseBuilder Response;
				Response.Textures.Add({ .Name = VisualizationEndpointOutput, .Texture = Mapping.Output, .Flags = EResourceExportFlags::TransformApplied });
				Response.Data = Data;
				Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
			}
		}
	}
}

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::LocalExposure
{
	bool IsVisualizationRequested(const FViewInfo& View)
	{
		return false;
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeLocalExposureInputs& Inputs)
	{
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
