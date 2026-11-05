// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"
#include "Templates/UniquePtr.h"

class FRDGBuilder;
class FSceneRenderer;

namespace UE::Renderer::ViewModes
{
	/**
	 * Composes view modes into the view family's render target, for the runtime viewport. Requests the endpoints its view
	 * modes need from the render, and composes the pending responses: layering, labels, legends, ...
	 * The requests should have no response pool, so their resources stay transient.
	 */
	class IRenderTargetViewModeCompositor
	{
	public:
		virtual ~IRenderTargetViewModeCompositor() = default;

		/**
		 * Translates the view mode settings (show flags, console variables, ...) of the renderer's views to requests, and adds
		 * them to its broker. Returns whether there's anything to compose.
		 */
		virtual bool AddRequests(FSceneRenderer& Renderer) = 0;

		/** Draws a view's view modes into Output, from the pending responses of the requests. */
		virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output) const = 0;
	};

	/** Composes the view modes of all systems, listed in the cpp. */
	class FRenderTargetViewModeCompositor final : public IRenderTargetViewModeCompositor
	{
	public:
		virtual bool AddRequests(FSceneRenderer& Renderer) override;
		virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output) const override;

		/** Composes all views into the view family's render target. Call at the end of the render's graph, before the broker finishes. */
		void ComposeViewFamily(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, FRDGTextureRef ViewFamilyTexture) const;

	private:
		/** The systems' compositors with requests, composed in this order. */
		TArray<TUniquePtr<IRenderTargetViewModeCompositor>> Compositors;
	};
}
