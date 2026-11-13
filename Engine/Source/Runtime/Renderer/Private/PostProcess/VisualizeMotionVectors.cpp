// Copyright Epic Games, Inc. All Rights Reserved.

#include "PostProcess/VisualizeMotionVectors.h"
#include "PostProcess/PostProcessing.h"
#include "ScreenPass.h"
#include "PixelShaderUtils.h"
#include "SceneViewState.h"
#include "RenderBroker.h"
#include "Visualization/MotionVectorsVisualization.h"
#include "Visualization/RenderTargetViewModeCompositor.h"

class FVisualizeMotionVectorsPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FVisualizeMotionVectorsPS);
	SHADER_USE_PARAMETER_STRUCT(FVisualizeMotionVectorsPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PrevDistortingDisplacementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  PrevDistortingDisplacementSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UndistortingDisplacementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  UndistortingDisplacementSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VelocityTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PrevColorTexture)

		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Color)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Velocity)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, PrevColor)

		SHADER_PARAMETER_SAMPLER(SamplerState, ColorSampler)
		SHADER_PARAMETER_SAMPLER(SamplerState, VelocitySampler)
		SHADER_PARAMETER_SAMPLER(SamplerState, DepthSampler)
		SHADER_PARAMETER_SAMPLER(SamplerState, PrevColorSampler)

		SHADER_PARAMETER(FScreenTransform, SvPositionToScreenPos)
		SHADER_PARAMETER(FScreenTransform, ScreenPosToVelocity)
		SHADER_PARAMETER(FScreenTransform, ScreenPosToColor)
		SHADER_PARAMETER(FScreenTransform, PrevScreenPosToPrevColor)
		SHADER_PARAMETER(int32, VisualizeType)

		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FVisualizeMotionVectorsPS, "/Engine/Private/MotionBlur/VisualizeMotionVectors.usf", "MainPS", SF_Pixel);

FScreenPassTexture AddVisualizeMotionVectorsPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeMotionVectorsInputs& Inputs, EVisualizeMotionVectors Visualize)
{
	check(Inputs.SceneColor.IsValid());
	check(Inputs.SceneDepth.IsValid());
	check(Inputs.SceneVelocity.IsValid());
	checkf(Inputs.SceneDepth.ViewRect == Inputs.SceneVelocity.ViewRect, TEXT("The implementation requires that depth and velocity have the same viewport."));

	checkf(Visualize != EVisualizeMotionVectors::ReprojectionAlignment || Inputs.History, TEXT("The reprojection alignment requires a history."));
	const FVisualizeMotionVectorsHistory* PrevHistory = Inputs.History ? &(View.PrevViewInfo.*Inputs.History) : nullptr;

	FScreenPassTexture PrevColor;
	if (PrevHistory && PrevHistory->SceneColor.IsValid())
	{
		PrevColor.Texture = GraphBuilder.RegisterExternalTexture(PrevHistory->SceneColor);
		PrevColor.ViewRect = PrevHistory->SceneColorRect;
	}
	else
	{
		PrevColor.Texture = GSystemTextures.GetBlackDummy(GraphBuilder);
		PrevColor.ViewRect = FIntRect(0, 0, 1, 1);
	}

	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	{
		if (!Output.IsValid())
		{
			Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Inputs.SceneColor, View.GetOverwriteLoadAction(), TEXT("MotionVectors.Visualize"));
		}

		FVisualizeMotionVectorsPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FVisualizeMotionVectorsPS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;

		PassParameters->PrevDistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
		PassParameters->PrevDistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->UndistortingDisplacementTexture = GSystemTextures.GetBlackDummy(GraphBuilder);
		PassParameters->UndistortingDisplacementSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		if (PrevHistory && PrevHistory->DistortingDisplacementTexture.IsValid())
		{
			PassParameters->PrevDistortingDisplacementTexture = GraphBuilder.RegisterExternalTexture(PrevHistory->DistortingDisplacementTexture);
		}
		if (Inputs.LensDistortionLUT.IsEnabled())
		{
			PassParameters->UndistortingDisplacementTexture = Inputs.LensDistortionLUT.UndistortingDisplacementTexture;
		}

		PassParameters->ColorTexture = Inputs.SceneColor.Texture;
		PassParameters->DepthTexture = Inputs.SceneDepth.Texture;
		PassParameters->VelocityTexture = Inputs.SceneVelocity.Texture;
		PassParameters->PrevColorTexture = PrevColor.Texture;

		PassParameters->Color = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.SceneColor));
		PassParameters->Velocity = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.SceneDepth));
		PassParameters->PrevColor = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(PrevColor));

		PassParameters->ColorSampler     = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->VelocitySampler  = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->DepthSampler     = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->PrevColorSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

		PassParameters->SvPositionToScreenPos = (
			FScreenTransform::SvPositionToViewportUV(Output.ViewRect) *
			FScreenTransform::ViewportUVToScreenPos);
		PassParameters->ScreenPosToColor = FScreenTransform::ChangeTextureBasisFromTo(
			Inputs.SceneColor, FScreenTransform::ETextureBasis::ScreenPosition, FScreenTransform::ETextureBasis::TextureUV);
		PassParameters->ScreenPosToVelocity = FScreenTransform::ChangeTextureBasisFromTo(
			Inputs.SceneDepth, FScreenTransform::ETextureBasis::ScreenPosition, FScreenTransform::ETextureBasis::TextureUV);
		PassParameters->PrevScreenPosToPrevColor = FScreenTransform::ChangeTextureBasisFromTo(
			PrevColor, FScreenTransform::ETextureBasis::ScreenPosition, FScreenTransform::ETextureBasis::TextureUV);
		PassParameters->VisualizeType = int32(Visualize);

		PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

		TShaderMapRef<FVisualizeMotionVectorsPS> PixelShader(View.ShaderMap);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("VisualizeMotionVectors %dx%d", Output.ViewRect.Width(), Output.ViewRect.Height()),
			PixelShader,
			PassParameters,
			Output.ViewRect);
	}

	// Only the reprojection alignment reads the history.
	if (Visualize == EVisualizeMotionVectors::ReprojectionAlignment && View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
	{
		FVisualizeMotionVectorsHistory& History = View.ViewState->PrevFrameViewInfo.*Inputs.History;
		GraphBuilder.QueueTextureExtraction(Inputs.SceneColor.Texture, &History.SceneColor);
		History.SceneColorRect = Inputs.SceneColor.ViewRect;
		History.DistortingDisplacementTexture = nullptr;
		if (Inputs.LensDistortionLUT.IsEnabled())
		{
			GraphBuilder.QueueTextureExtraction(Inputs.LensDistortionLUT.DistortingDisplacementTexture, &History.DistortingDisplacementTexture);
		}
	}

	return MoveTemp(Output);
}

bool UE::Renderer::MotionVectors::IsVisualizationEndpointRequested(TConstArrayView<FViewInfo> Views)
{
#if UE_WITH_RENDER_VISUALIZATION
	if (!Views.IsEmpty())
	{
		const FNameBuilder EndpointName(VisualizationEndpoint);
		return Requests::FBroker::Get(Views[0]).HasRequestForEndpointStartingWith(EndpointName);
	}
#endif
	return false;
}

void UE::Renderer::MotionVectors::RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FVisualizeMotionVectorsInputs& Inputs, EDisplayColorEncoding SceneColorEncoding)
{
#if UE_WITH_RENDER_VISUALIZATION
	using namespace UE::Renderer::Requests;
	static const FText Description = INVTEXT(
		"Reprojection alignment of the post processing chain's scene color, at its resolution, after the tonemapper: where velocity was\n"
		"rendered (opaque surfaces; translucent ones only when the renderer renders translucency velocity for its own use), the average\n"
		"luminance of this and the previous frame's scene color reprojected with the motion vectors, plus their absolute difference, so\n"
		"misaligned motion vectors show in color. Elsewhere, the luminance, darkened in a checkerboard.\n"
		"The previous frame's scene color is kept by the endpoint's answer for the view in the previous frame; without one, or without a view\n"
		"state, there is no history.\n"
		"Color: the format of scene color, display-referred, in the encoding reported in the data; alpha is scene color's, where velocity\n"
		"was rendered the smaller of this and the reprojected previous frame's.\n"
		"Data: the encoding.");

	FBroker& Broker = FBroker::Get(View);
	const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, {
		.EndpointName = VisualizationEndpoint,
		.PrimaryOutput = VisualizationEndpointOutput,
		.Description = Description });
	if (Requests.IsEmpty())
	{
		return;
	}

	// The renderer renders velocity for this endpoint's requests, see IsVisualizationEndpointRequested, unless the render can't.
	if (!Inputs.SceneVelocity.IsValid())
	{
		for (const FRequest* Request : Requests)
		{
			Broker.Fail(*Request, EResultCode::Unavailable, NSLOCTEXT("MotionVectors", "NoVelocity", "This render doesn't render velocity."));
		}
		return;
	}

	FVisualizeMotionVectorsInputs PassInputs = Inputs;
	PassInputs.History = &FPreviousViewInfo::MotionVectorsEndpointHistory;
	const FScreenPassTexture Color = AddVisualizeMotionVectorsPass(GraphBuilder, View, PassInputs, EVisualizeMotionVectors::ReprojectionAlignment);

	FMotionVectorsVisualizationResponseData Data;
	Data.Encoding = SceneColorEncoding;

	// Every request gets the same texture: the broker crops and scales it into each request's output.
	for (const FRequest* Request : Requests)
	{
		FResponseBuilder Response;
		Response.Textures.Add({ .Name = VisualizationEndpointOutput, .Texture = Color });
		Response.Data = FInstancedStruct::Make(Data);
		Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
	}
#endif
}