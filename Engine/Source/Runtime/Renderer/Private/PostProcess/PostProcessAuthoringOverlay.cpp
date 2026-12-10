// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessAuthoringOverlay.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/EditorShowFlags.h"
#include "PixelShaderUtils.h"
#include "PostProcess/DisplayComposite.h"
#include "PostProcess/PostProcessCompositeDebugPrimitives.h"
#include "PostProcess/PostProcessCompositeEditorPrimitives.h"
#include "PostProcess/PostProcessCompositePrimitivesCommon.h"
#if WITH_EDITOR
	#include "PostProcess/PostProcessSelectionOutline.h"
#endif
#include "PostProcess/PostProcessing.h" // IsPostProcessingWithAlphaChannelSupported
#include "RenderBroker.h"
#include "SceneRendering.h"
#include "Visualization/PrimitiveOcclusionVisualization.h"
#include "Visualization/ShadowFrustumsVisualization.h"

FAuthoringOverlayLayers GetAuthoringOverlayLayers(const FViewInfo& View, EShadingPath ShadingPath)
{
	FAuthoringOverlayLayers Layers;

#if UE_ENABLE_DEBUG_DRAWING
	const FEngineShowFlags& EngineShowFlags = View.Family->EngineShowFlags;

	// Also true for wireframe when the authoring overlay is disabled, since the wireframe scene is drawn into the editor primitive textures.
	Layers.bEditorPrimitives = FSceneRenderer::ShouldCompositeEditorPrimitives(View);

	if (EngineShowFlags.As<FEditorShowFlags>().AuthoringOverlay)
	{
#if WITH_EDITOR
		Layers.bSelectionOutline = GIsEditor && EngineShowFlags.As<FEditorShowFlags>().Selection && EngineShowFlags.As<FEditorShowFlags>().SelectionOutline && !EngineShowFlags.As<FPrimitiveShowFlags>().Wireframe && !EngineShowFlags.As<FVisualizeShowFlags>().VisualizeHDR;
#endif

		// Debug primitive compositing does not currently support mobile multi-view
		const bool bUnsupportedMobileMultiView = ShadingPath == EShadingPath::Mobile && View.UsesMobileMultiViewShaders();
		Layers.bDebugPrimitives = IsDebugPrimitivePassEnabled(View) && !bUnsupportedMobileMultiView;
	}
#endif

	return Layers;
}

#if UE_ENABLE_DEBUG_DRAWING
struct FCompositeAuthoringOverlayInputs
{
	// [Optional] Render to the specified output. If invalid, a new texture is created and returned.
	FScreenPassRenderTarget OverrideOutput;

	// [Optional] Render the depth to the specified output. Requires Overlay.Depth.
	FScreenPassRenderTarget OverrideDepthOutput;

	// [Required] The scene color to composite the overlay onto.
	FScreenPassTexture SceneColor;

	// [Required] The overlay to composite.
	FAuthoringOverlay Overlay;

	// Encoding of SceneColor, which the overlay is transformed to.
	EDisplayColorEncoding SceneColorEncoding = EDisplayColorEncoding::OutputDevice;
};

class FCompositeAuthoringOverlayPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FCompositeAuthoringOverlayPS);
	SHADER_USE_PARAMETER_STRUCT(FCompositeAuthoringOverlayPS, FGlobalShader);

	class FWriteDepth : SHADER_PERMUTATION_BOOL("WRITE_DEPTH");
	class FMSAAOverlay : SHADER_PERMUTATION_BOOL("MSAA_OVERLAY");
	using FPermutationDomain = TShaderPermutationDomain<FWriteDepth, FMSAAOverlay>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return !PermutationVector.Get<FMSAAOverlay>() || RHISupportsMSAA(Parameters.Platform);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Color)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, ColorSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OverlayColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, OverlayDepthTexture)
		SHADER_PARAMETER(FScreenTransform, PassSvPositionToViewportUV)
		SHADER_PARAMETER(FScreenTransform, ViewportUVToColorUV)
		SHADER_PARAMETER(uint32, bProcessAlpha)
		SHADER_PARAMETER(uint32, bClearAlpha)
		SHADER_PARAMETER_STRUCT_INCLUDE(FDisplayEncodingParameters, DisplayEncoding)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FCompositeAuthoringOverlayPS, "/Engine/Private/PostProcessAuthoringOverlay.usf", "MainCompositeAuthoringOverlayPS", SF_Pixel);

// Creates a cleared overlay matching SceneColor. bWithDepth allocates the depth needed to write the view family depth output.
static FAuthoringOverlay CreateAuthoringOverlay(FRDGBuilder& GraphBuilder, const FScreenPassTexture& SceneColor, bool bWithDepth, uint32 NumSamples)
{
	check(SceneColor.IsValid());

	const FIntPoint Extent = SceneColor.Texture->Desc.Extent;

	FAuthoringOverlay Overlay;

	const FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(
		Extent,
		FAuthoringOverlay::ColorFormat,
		FClearValueBinding::Transparent,
		TexCreate_ShaderResource | TexCreate_RenderTargetable,
		/* NumMips = */ 1,
		NumSamples);
	Overlay.Color = FScreenPassTexture(GraphBuilder.CreateTexture(ColorDesc, TEXT("Composite.AuthoringOverlay")), SceneColor.ViewRect);
	AddClearRenderTargetPass(GraphBuilder, Overlay.Color.Texture);

	if (bWithDepth)
	{
		const FRDGTextureDesc DepthDesc = FRDGTextureDesc::Create2D(
			Extent,
			FAuthoringOverlay::DepthFormat,
			FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_RenderTargetable,
			/* NumMips = */ 1,
			NumSamples);
		Overlay.Depth = GraphBuilder.CreateTexture(DepthDesc, TEXT("Composite.AuthoringOverlayDepth"));
	}

	return Overlay;
}

// Composites the overlay onto scene color, applying the display transform to the overlay. This is the only point where editor
// and debug primitives reach scene color.
static FScreenPassTexture AddCompositeAuthoringOverlayPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FCompositeAuthoringOverlayInputs& Inputs)
{
	check(Inputs.SceneColor.IsValid());
	check(Inputs.Overlay.IsValid());
	// The shader addresses the overlay with scene color texture coordinates.
	check(Inputs.Overlay.Color.ViewRect == Inputs.SceneColor.ViewRect);
	check(Inputs.Overlay.Color.Texture->Desc.Extent == Inputs.SceneColor.Texture->Desc.Extent);

	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Inputs.SceneColor, View.GetOverwriteLoadAction(), TEXT("Composite.Primitives"));
	}

	const FScreenPassRenderTarget& DepthOutput = Inputs.OverrideDepthOutput;
	const bool bWriteDepth = DepthOutput.IsValid() && Inputs.Overlay.Depth != nullptr;
	const bool bMSAAOverlay = Inputs.Overlay.Color.Texture->Desc.NumSamples > 1;
	check(!bMSAAOverlay || Output.Texture->Desc.NumSamples == Inputs.Overlay.Color.Texture->Desc.NumSamples);
	const FScreenPassTextureViewport ColorViewport(Inputs.SceneColor);

	FCompositeAuthoringOverlayPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCompositeAuthoringOverlayPS::FParameters>();
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();
	if (bWriteDepth)
	{
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(DepthOutput.Texture, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite);
		verify(Output.Texture->Desc.NumSamples == DepthOutput.Texture->Desc.NumSamples);
	}

	PassParameters->Color = GetScreenPassTextureViewportParameters(ColorViewport);
	PassParameters->ColorTexture = Inputs.SceneColor.Texture;
	PassParameters->ColorSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->OverlayColorTexture = Inputs.Overlay.Color.Texture;
	PassParameters->OverlayDepthTexture = bWriteDepth ? Inputs.Overlay.Depth : nullptr;
	PassParameters->PassSvPositionToViewportUV = FScreenTransform::SvPositionToViewportUV(Output.ViewRect);
	PassParameters->ViewportUVToColorUV = FScreenTransform::ChangeTextureBasisFromTo(
		ColorViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->bProcessAlpha = IsPostProcessingWithAlphaChannelSupported();
	PassParameters->bClearAlpha = Inputs.Overlay.bClearSceneAlpha;
	PassParameters->DisplayEncoding = GetDisplayEncodingParameters(View, Inputs.SceneColorEncoding);

	FCompositeAuthoringOverlayPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FCompositeAuthoringOverlayPS::FWriteDepth>(bWriteDepth);
	PermutationVector.Set<FCompositeAuthoringOverlayPS::FMSAAOverlay>(bMSAAOverlay);
	TShaderMapRef<FCompositeAuthoringOverlayPS> PixelShader(View.ShaderMap, PermutationVector);

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("CompositeAuthoringOverlay %dx%d", Output.ViewRect.Width(), Output.ViewRect.Height()),
		PixelShader,
		PassParameters,
		Output.ViewRect,
		/* BlendState = */ nullptr,
		/* RasterizerState = */ nullptr,
		bWriteDepth ? TStaticDepthStencilState<true, CF_Always>::GetRHI() : nullptr);

	return MoveTemp(Output);
}

FScreenPassTexture AddAuthoringOverlayPasses(
	FRDGBuilder& GraphBuilder,
	const FSceneRendererBase& SceneRenderer,
	const FViewInfo& View,
	int32 ViewIndex,
	FSceneUniformBuffer& SceneUniformBuffer,
	const FAuthoringOverlayPassInputs& Inputs)
{
	RDG_EVENT_SCOPE(GraphBuilder, "AuthoringOverlay");

	// Only editor primitives write the view family depth output.
	const bool bWithDepth = WITH_EDITOR && Inputs.Layers.bEditorPrimitives && Inputs.OverrideDepthOutput.IsValid();

	// A multisampled output (the MeshEdges wireframe capture) needs the editor primitives' per-sample coverage, which a resolved
	// overlay would lose. Only the editor primitive layer copies samples, so the other layers keep a single sample overlay.
	uint32 NumOverlaySamples = 1;
	if (Inputs.OverrideOutput.IsValid()
		&& Inputs.OverrideOutput.Texture->Desc.NumSamples > 1
		&& Inputs.OverrideOutput.Texture->Desc.NumSamples == View.GetSceneTexturesConfig().EditorPrimitiveNumSamples
		&& Inputs.Layers.bEditorPrimitives
		&& !Inputs.Layers.bSelectionOutline
		&& !Inputs.Layers.bDebugPrimitives)
	{
		NumOverlaySamples = Inputs.OverrideOutput.Texture->Desc.NumSamples;
	}

	FAuthoringOverlay AuthoringOverlay = CreateAuthoringOverlay(GraphBuilder, Inputs.SceneColor, bWithDepth, NumOverlaySamples);

	// Upsampled once for all layers: each layer would compute the same result and write the same history.
	FScreenPassTexture StableSceneDepth = Inputs.SceneDepth;
	FVector2f StableSceneDepthJitter = FVector2f(View.TemporalJitterPixels);
	if (IsTemporalAccumulationBasedMethod(View.AntiAliasingMethod) && Inputs.SceneColor.ViewRect != Inputs.SceneDepth.ViewRect)
	{
		TemporalUpscaleDepthPass(GraphBuilder, View, Inputs.SceneColor, StableSceneDepth, StableSceneDepthJitter);
	}

#if WITH_EDITOR
	if (Inputs.Layers.bSelectionOutline)
	{
		FSelectionOutlineInputs PassInputs;
		PassInputs.SceneColor = Inputs.SceneColor;
		PassInputs.StableSceneDepth = StableSceneDepth;
		PassInputs.SceneTextures = Inputs.SceneTextures;
		PassInputs.LensDistortionLUT = Inputs.LensDistortionLUT;

		FRDGTextureRef LocalDepthStencilTexture = nullptr;
		FRDGTextureRef& DepthStencilTexture = Inputs.InstancedEditorDepthTexture ? *Inputs.InstancedEditorDepthTexture : LocalDepthStencilTexture;
		AddSelectionOutlinePass(GraphBuilder, View, SceneUniformBuffer, PassInputs, Inputs.NaniteRasterResults, DepthStencilTexture, AuthoringOverlay);
	}
#endif

	if (Inputs.Layers.bEditorPrimitives)
	{
		check(Inputs.InstanceCullingManager);

		FEditorPrimitiveInputs PassInputs;
		PassInputs.SceneColor = Inputs.SceneColor;
		PassInputs.SceneDepth = Inputs.SceneDepth;
		PassInputs.StableSceneDepth = StableSceneDepth;
		PassInputs.StableSceneDepthJitter = StableSceneDepthJitter;
		PassInputs.ShadingPath = Inputs.ShadingPath;
		PassInputs.LensDistortionLUT = Inputs.LensDistortionLUT;
#if WITH_EDITOR
		PassInputs.OccludedDitheringPatternSize = View.CompositePrimitiveParams.OccludedDitheringPatternSize;
		PassInputs.OccludedDithering = View.CompositePrimitiveParams.OccludedDithering;
		PassInputs.OccludedBrightness = View.CompositePrimitiveParams.OccludedBrightness;
#endif
		AddEditorPrimitivePass(GraphBuilder, SceneRenderer, View, PassInputs, *Inputs.InstanceCullingManager, AuthoringOverlay);
	}

	if (Inputs.Layers.bDebugPrimitives)
	{
		FDebugPrimitiveInputs PassInputs;
		PassInputs.SceneColor = Inputs.SceneColor;
		PassInputs.SceneDepth = Inputs.SceneDepth;
		PassInputs.StableSceneDepth = StableSceneDepth;
		PassInputs.StableSceneDepthJitter = StableSceneDepthJitter;
		PassInputs.LensDistortionLUT = Inputs.LensDistortionLUT;
		PassInputs.VirtualShadowMapArray = Inputs.VirtualShadowMapArray;
		PassInputs.bUseMetalMSAAHDRDecode = Inputs.bUseMetalMSAAHDRDecode;

		if (const FElementDrawer* ShadowFrustums = UE::Renderer::ShadowFrustums::GetOverlayElementDrawer(SceneRenderer, ViewIndex))
		{
			PassInputs.ElementDrawers.Add(ShadowFrustums);
		}

		if (const FElementDrawer* PrimitiveOcclusion = UE::Renderer::PrimitiveOcclusion::GetOverlayElementDrawer(SceneRenderer, ViewIndex))
		{
			PassInputs.ElementDrawers.Add(PrimitiveOcclusion);
		}

		AddDebugPrimitivePass(GraphBuilder, View, ViewIndex, SceneUniformBuffer, PassInputs, AuthoringOverlay);
	}

	using namespace UE::Renderer::Requests;
	static const FText Description = NSLOCTEXT("Renderer", "AuthoringOverlayDescription", "Overlay of selection outlines, editor and debug primitives. Linear premultiplied color, coverage in alpha.");
	FBroker& Broker = FBroker::Get(View);
	for (const FRequest* Request : Broker.Offer(View, { .EndpointName = UE::Renderer::PostProcess::Endpoints::AuthoringOverlay, .PrimaryOutput = TEXT("Color"), .Description = Description }))
	{
		// A multisampled overlay only exists for the MeshEdges wireframe capture, which isn't composited elsewhere.
		if (AuthoringOverlay.Color.Texture->Desc.NumSamples > 1)
		{
			Broker.Fail(*Request, EResultCode::Unavailable, NSLOCTEXT("Renderer", "AuthoringOverlayMSAA", "The authoring overlay is multisampled in this render."));
		}
		else
		{
			FResponseBuilder Response;
			Response.Textures.Add({ .Name = TEXT("Color"), .Texture = AuthoringOverlay.Color, .Flags = EResourceExportFlags::None });
			Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
		}
	}

	FCompositeAuthoringOverlayInputs CompositeInputs;
	CompositeInputs.OverrideOutput = Inputs.OverrideOutput;
	CompositeInputs.OverrideDepthOutput = Inputs.OverrideDepthOutput;
	CompositeInputs.SceneColor = Inputs.SceneColor;
	CompositeInputs.Overlay = AuthoringOverlay;
	CompositeInputs.SceneColorEncoding = Inputs.SceneColorEncoding;
	return AddCompositeAuthoringOverlayPass(GraphBuilder, View, CompositeInputs);
}
#endif
