// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GBufferHintsVisualization.h"
#include "ShowFlags/DebugShowFlags.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION

#include "CanvasTypes.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "PostProcess/DisplayComposite.h"
#include "PostProcess/PostProcessEndpoints.h"
#include "RayTracing/RaytracingOptions.h"
#include "RenderBroker.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "SceneTextureParameters.h"
#include "SceneTextures.h"
#include "ScreenPass.h"
#include "UnrealEngine.h"

#define LOCTEXT_NAMESPACE "GBufferHintsVisualization"

/** Writes GBufferHints.Advice. */
class FGBufferHintsAdvicePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGBufferHintsAdvicePS);
	SHADER_USE_PARAMETER_STRUCT(FGBufferHintsAdvicePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OriginalSceneColorTexture)
		SHADER_PARAMETER(FIntPoint, ViewRectMin)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_ADVICE_PS"), 1);
		OutEnvironment.SetRenderTargetOutputFormat(0, PF_R8_UINT);
	}
};

IMPLEMENT_GLOBAL_SHADER(FGBufferHintsAdvicePS, "/Engine/Private/PostProcessGBufferHints.usf", "AdvicePS", SF_Pixel);

/** Outlines the pixels of GBufferHints.Advice with advice. */
class FGBufferHintsVisualizePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGBufferHintsVisualizePS);
	SHADER_USE_PARAMETER_STRUCT(FGBufferHintsVisualizePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, AdviceTexture)
		SHADER_PARAMETER(FIntPoint, AdviceMin)
		SHADER_PARAMETER(FIntPoint, AdviceSize)
		SHADER_PARAMETER(FVector4f, OutputToAdviceUV)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("SHADER_VISUALIZE_PS"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FGBufferHintsVisualizePS, "/Engine/Private/PostProcessGBufferHints.usf", "VisualizePS", SF_Pixel);

namespace UE::Renderer::GBufferHints
{
	namespace
	{
		void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, bool bRendersGBuffer)
		{
			using namespace UE::Renderer::Requests;
			static const FText Description = INVTEXT(
				"Per pixel advice on the material attributes in the GBuffer.\n"
				"Advice: R8_UINT at render resolution:\n"
				" 0: plausible material\n"
				" 2: unrealistic, darker than any material in nature\n"
				" 3: impossible, reflects more light than it receives\n"
				"Deferred shading only, not with Substrate's adaptive GBuffer, not in shipping builds.");

			FBroker& Broker = FBroker::Get(View);
			const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, { .EndpointName = AdviceEndpoint, .PrimaryOutput = AdviceEndpointOutput, .Description = Description });
			if (Requests.IsEmpty())
			{
				return;
			}

			const FSceneTextures* SceneTextures = View.GetSceneTexturesChecked();
			if (!bRendersGBuffer || IsMobilePlatform(View.GetShaderPlatform()) || View.GetFeatureLevel() < ERHIFeatureLevel::SM5 || IsForwardShadingEnabled(View.GetShaderPlatform())
				|| (Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(View.GetShaderPlatform())) || !SceneTextures)
			{
				for (const FRequest* Request : Requests)
				{
					Broker.Fail(*Request, EResultCode::Unavailable, LOCTEXT("AdviceUnavailable", "The advice needs the legacy GBuffer of the deferred renderer, which depth-only renders, forward shading and Substrate's adaptive GBuffer don't provide."));
				}
				return;
			}

			RDG_EVENT_SCOPE(GraphBuilder, "GBufferHints.Advice");

			const FIntPoint ViewSize = View.ViewRect.Size();
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(ViewSize, PF_R8_UINT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable);
			FRDGTextureRef Advice = GraphBuilder.CreateTexture(Desc, TEXT("GBufferHints.Advice"));

			FGBufferHintsAdvicePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FGBufferHintsAdvicePS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->SceneTextures = SceneTextures->UniformBuffer;
			PassParameters->OriginalSceneColorTexture = SceneTextures->Color.Resolve;
			PassParameters->ViewRectMin = View.ViewRect.Min;
			PassParameters->RenderTargets[0] = FRenderTargetBinding(Advice, ERenderTargetLoadAction::ENoAction);

			TShaderMapRef<FGBufferHintsAdvicePS> PixelShader(View.ShaderMap);
			FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("Advice"), PixelShader, PassParameters, FIntRect(FIntPoint::ZeroValue, ViewSize));

			for (const FRequest* Request : Requests)
			{
				FResponseBuilder Response;
				// Not copied: nothing writes the advice afterwards.
				Response.Textures.Add({ .Name = AdviceEndpointOutput, .Texture = FScreenPassTexture(Advice), .Flags = EResourceExportFlags::None });
				Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
			}
		}
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer)
	{
		// Depth-only renders and ray traced overlays skip the base pass.
		const bool bRendersGBuffer = SceneRenderer.GetRendererOutput() == FSceneRenderer::ERendererOutput::FinalSceneColor
			&& !HasRayTracedOverlay(SceneRenderer.ViewFamily);

		for (const FViewInfo& View : SceneRenderer.Views)
		{
			RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
			RespondToEndpointRequests(GraphBuilder, View, bRendersGBuffer);
		}
	}
}

namespace UE::Renderer::GBufferHints::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		/** The advice of the output's view rect as presented, in display-referred straight alpha. */
		FScreenPassTexture AddAdviceOverlayPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Advice, const FScreenPassRenderTarget& Output)
		{
			// Drawn at the output resolution, so the dot pattern stays one output pixel in size.
			const FIntPoint OverlaySize = Output.ViewRect.Size();
			const FBox2f CropUVRect = GetViewCropUVRect(View);
			const FRDGTextureDesc OverlayDesc = FRDGTextureDesc::Create2D(OverlaySize, PF_B8G8R8A8, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable);
			FRDGTextureRef Overlay = GraphBuilder.CreateTexture(OverlayDesc, TEXT("GBufferHints.AdviceVisualization"));

			FGBufferHintsVisualizePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FGBufferHintsVisualizePS::FParameters>();
			PassParameters->AdviceTexture = Advice.Texture;
			PassParameters->AdviceMin = Advice.ViewRect.Min;
			PassParameters->AdviceSize = Advice.ViewRect.Size();
			PassParameters->OutputToAdviceUV = FVector4f(CropUVRect.GetSize() / FVector2f(OverlaySize), CropUVRect.Min);
			PassParameters->RenderTargets[0] = FRenderTargetBinding(Overlay, ERenderTargetLoadAction::ENoAction);

			TShaderMapRef<FGBufferHintsVisualizePS> PixelShader(View.ShaderMap);
			FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("Advice"), PixelShader, PassParameters, FIntRect(FIntPoint::ZeroValue, OverlaySize));

			return FScreenPassTexture(Overlay);
		}

		void AddLegendPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output)
		{
			AddDrawViewCanvasPass(GraphBuilder, RDG_EVENT_NAME("Legend"), View, Output, [](FCanvas& Canvas)
			{
				const float X = 30.0f;
				const float YStep = 14.0f;
				float Y = 8.0f;

				Canvas.DrawShadowedString(X, Y += YStep, TEXT("GBufferHints"), GetStatsFont(), FLinearColor(1, 1, 1));

				Y += YStep;

				Canvas.DrawShadowedString(X, Y += YStep, TEXT("Yellow: Unrealistic material (In nature even black materials reflect a small amount of light)"), GetStatsFont(), FLinearColor(0.8f, 0.8f, 0));
				Canvas.DrawShadowedString(X, Y += YStep, TEXT("Red: Impossible material (This material emits more light than it receives)"), GetStatsFont(), FLinearColor(1, 0, 0));
			});
		}

		class FGBufferHintsViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				if (!Renderer.ViewFamily.EngineShowFlags.As<FDebugShowFlags>().GBufferHints)
				{
					return false;
				}

				ViewRequests.SetNum(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					FViewRequests& Requested = ViewRequests[ViewIndex];
					Requested.Advice = AddViewRequest(Renderer, ViewIndex, AdviceEndpoint);

					// The advice is drawn over the scene color and the authoring overlay.
					Requested.SceneColor = AddViewRequest(Renderer, ViewIndex, PostProcess::Endpoints::SceneColor);
					Requested.AuthoringOverlay = AddViewRequest(Renderer, ViewIndex, PostProcess::Endpoints::AuthoringOverlay);
				}
				return true;
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override
			{
				if (!ViewRequests.IsValidIndex(ViewIndex))
				{
					return;
				}

				const FViewRequests& Requested = ViewRequests[ViewIndex];
				const FScreenPassTexture Advice = GetTexture(GetResponse(Renderer, Requested.Advice));
				if (!Advice.IsValid())
				{
					return;
				}

				RDG_EVENT_SCOPE(GraphBuilder, "GBufferHintsVisualization");

				const FViewInfo& View = Renderer.Views[ViewIndex];
				const FViewLayer Layers[] =
				{
					{ .Texture = GetTexture(GetResponse(Renderer, Requested.AuthoringOverlay)) },
					// The colors are display-referred, as they were drawn over the tonemapped scene color.
					{ .Texture = AddAdviceOverlayPass(GraphBuilder, View, Advice, Output), .Flags = EDisplayCompositeFlags::StraightAlpha | EDisplayCompositeFlags::SRGB, .bCroppedToOutput = true },
				};
				AddViewLayersPass(GraphBuilder, View, GetTexture(GetResponse(Renderer, Requested.SceneColor)), false, Layers, Output, OutputEncoding);

				AddLegendPass(GraphBuilder, View, Output);
			}

		private:
			struct FViewRequests
			{
				TSharedPtr<const Requests::FRequest> Advice;
				TSharedPtr<const Requests::FRequest> SceneColor;
				TSharedPtr<const Requests::FRequest> AuthoringOverlay;
			};

			/** Per view. */
			TArray<FViewRequests, TInlineAllocator<1>> ViewRequests;
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FGBufferHintsViewModeCompositor>();
	}
}

#undef LOCTEXT_NAMESPACE

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::GBufferHints::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
