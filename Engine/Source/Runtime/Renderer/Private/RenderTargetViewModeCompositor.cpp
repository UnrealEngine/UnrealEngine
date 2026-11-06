// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderTargetViewModeCompositor.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "VirtualShadowMaps/VirtualShadowMapVisualization.h"
#include "VisualizeTexture.h"

namespace UE::Renderer::ViewModes
{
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
			VirtualShadowMap::ViewModes::CreateRenderTargetViewModeCompositor(),
			VisualizeTexture::CreateRenderTargetViewModeCompositor(),
		};

		for (TUniquePtr<IRenderTargetViewModeCompositor>& Compositor : AllCompositors)
		{
			if (Compositor && Compositor->AddRequests(Renderer))
			{
				Compositors.Add(MoveTemp(Compositor));
			}
		}
		return !Compositors.IsEmpty();
	}

	void FRenderTargetViewModeCompositor::Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output) const
	{
		for (const TUniquePtr<IRenderTargetViewModeCompositor>& Compositor : Compositors)
		{
			Compositor->Compose(GraphBuilder, Renderer, ViewIndex, Output);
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
			Compose(GraphBuilder, Renderer, ViewIndex, FScreenPassRenderTarget(ViewFamilyTexture, OutputRect, ERenderTargetLoadAction::ELoad));
		}
	}
}
