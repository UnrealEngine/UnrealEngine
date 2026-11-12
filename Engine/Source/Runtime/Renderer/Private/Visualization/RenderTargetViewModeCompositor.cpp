// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderTargetViewModeCompositor.h"
#include "AmbientLightingVolumeVisualization.h"
#include "GlobalShader.h"
#include "IlluminanceMeterVisualization.h"
#include "LightFunctionAtlasVisualization.h"
#include "LocalFogVolumeVisualization.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "ToonProfileVisualization.h"
#include "VirtualShadowMaps/VirtualShadowMapVisualization.h"
#include "VisualizeTexture.h"

class FDesaturatePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDesaturatePS);
	SHADER_USE_PARAMETER_STRUCT(FDesaturatePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDesaturatePS, "/Engine/Private/Desaturate.usf", "DesaturatePS", SF_Pixel);

namespace UE::Renderer::ViewModes
{
	TSharedRef<const Requests::FRequest> AddViewRequest(FSceneRenderer& Renderer, int32 ViewIndex, FName Endpoint, float Scale)
	{
		TSharedRef<Requests::FRequest> Request = MakeShared<Requests::FRequest>();
		Request->Endpoint = Endpoint;
		Request->Context = Renderer.ViewFamily.RenderContext;
		Request->ViewIndex = ViewIndex;
		Request->AcceptedAccess = ERenderEndpointAccess::Internal;
		if (Scale != 1.0f)
		{
			Request->OutputTransforms.Add(NAME_None, Requests::FOutputTransform{ .MaxScale = Scale });
		}
		Request->CreateDefaultResponsePool(0);
		Renderer.RenderBroker->AddRequest(Request);
		return Request;
	}

	const Requests::FPendingResponse* GetResponse(const FSceneRenderer& Renderer, const TSharedPtr<const Requests::FRequest>& Request)
	{
		if (!Request)
		{
			return nullptr;
		}

		const Requests::FPendingResponse* Response = Renderer.RenderBroker->GetPendingResponse(*Request);
		const bool bIsServed = Response && !Requests::IsError(Response->ResultCode) && Response->ResultCode != Requests::EResultCode::Limited;
		return bIsServed ? Response : nullptr;
	}

	FScreenPassTexture GetTexture(const Requests::FPendingResponse* Response)
	{
		if (!Response || Response->Textures.IsEmpty())
		{
			return FScreenPassTexture();
		}

		const Requests::FPendingResponseTexture& Texture = Response->Textures[0];
		return FScreenPassTexture(Texture.Texture, Texture.Transform.Viewport);
	}

	FScreenPassTexture GetTexture(const Requests::FPendingResponse* Response, FName Output)
	{
		const Requests::FPendingResponseTexture* Texture = Response ? Response->Textures.FindByPredicate([Output](const Requests::FPendingResponseTexture& Candidate)
		{
			return Candidate.Name == Output;
		}) : nullptr;
		return Texture ? FScreenPassTexture(Texture->Texture, Texture->Transform.Viewport) : FScreenPassTexture();
	}

	void AddDesaturatePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Input, const FScreenPassRenderTarget& Output)
	{
		TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);
		TShaderMapRef<FDesaturatePS> PixelShader(View.ShaderMap);

		FDesaturatePS::FParameters* Parameters = GraphBuilder.AllocParameters<FDesaturatePS::FParameters>();
		Parameters->InputTexture = Input.Texture;
		Parameters->InputSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("Desaturate"), View, FScreenPassTextureViewport(Output), FScreenPassTextureViewport(Input), VertexShader, PixelShader, Parameters);
	}

	void SetOutputEncoding(const FViewInfo& View, EDisplayColorEncoding Encoding)
	{
		check(View.Family && View.Family->bIsViewFamilyInfo);
		const FSceneRenderer& Renderer = *static_cast<const FSceneRenderer*>(View.Family->GetSceneRenderer());
		if (Renderer.ViewModeCompositor)
		{
			const int32 ViewIndex = UE_PTRDIFF_TO_INT32(&View - Renderer.Views.GetData());
			if (Renderer.ViewModeCompositor->OutputEncodings.IsValidIndex(ViewIndex))
			{
				Renderer.ViewModeCompositor->OutputEncodings[ViewIndex] = Encoding;
			}
		}
	}

	bool FRenderTargetViewModeCompositor::AddRequests(FSceneRenderer& Renderer)
	{
		// Hit proxies and families that don't resolve into their target have nothing to compose into.
		if (Renderer.ViewFamily.EngineShowFlags.HitProxies || !Renderer.ViewFamily.bResolveScene)
		{
			return false;
		}

		// Composed in this order.
		TUniquePtr<IRenderTargetViewModeCompositor> AllCompositors[] =
		{
			IlluminanceMeter::ViewModes::CreateRenderTargetCompositor(),
			ToonProfile::ViewModes::CreateRenderTargetCompositor(),
			LightFunctionAtlas::ViewModes::CreateRenderTargetCompositor(),
			LocalFogVolume::ViewModes::CreateRenderTargetCompositor(),
			AmbientLightingVolume::ViewModes::CreateRenderTargetCompositor(),
			VirtualShadowMap::ViewModes::CreateRenderTargetCompositor(),
			VisualizeTexture::CreateRenderTargetCompositor(),
		};

		for (TUniquePtr<IRenderTargetViewModeCompositor>& Compositor : AllCompositors)
		{
			if (Compositor && Compositor->AddRequests(Renderer))
			{
				Compositors.Add(MoveTemp(Compositor));
			}
		}
		OutputEncodings.Init(EDisplayColorEncoding::OutputDevice, Renderer.Views.Num());
		return !Compositors.IsEmpty();
	}

	void FRenderTargetViewModeCompositor::Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const
	{
		for (const TUniquePtr<IRenderTargetViewModeCompositor>& Compositor : Compositors)
		{
			Compositor->Compose(GraphBuilder, Renderer, ViewIndex, Output, OutputEncoding);
		}
	}

	void FRenderTargetViewModeCompositor::ComposeViewFamily(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, FRDGTextureRef ViewFamilyTexture) const
	{
		if (!ViewFamilyTexture)
		{
			return;
		}

		RDG_EVENT_SCOPE(GraphBuilder, "RenderTargetViewModeCompositor");

		RDG_GPU_MASK_SCOPE(GraphBuilder, Renderer.RenderTargetGPUMask);

		for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
		{
			const FViewInfo& View = Renderer.Views[ViewIndex];

			// See FScreenPassRenderTarget::CreateViewFamilyOutput
			const FIntRect OutputRect = View.PrimaryScreenPercentageMethod == EPrimaryScreenPercentageMethod::RawOutput ? View.ViewRect : View.UnscaledViewRect;
			Compose(GraphBuilder, Renderer, ViewIndex, FScreenPassRenderTarget(ViewFamilyTexture, OutputRect, ERenderTargetLoadAction::ELoad), OutputEncodings[ViewIndex]);
		}
	}
}
