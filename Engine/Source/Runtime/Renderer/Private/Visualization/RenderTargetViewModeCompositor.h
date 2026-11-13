// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PostProcess/PostProcessEndpoints.h"
#include "RenderBroker.h"
#include "ScreenPass.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

/** Whether the renderer's visualization endpoints and view mode compositors are compiled in. */
#ifndef UE_WITH_RENDER_VISUALIZATION
#define UE_WITH_RENDER_VISUALIZATION (!UE_BUILD_SHIPPING)
#endif

class FCanvas;
class FRDGBuilder;
class FSceneRenderer;
class FViewInfo;
enum class EDisplayCompositeFlags : uint8;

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

		/** Draws a view's view modes into Output. */
		virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const = 0;
	};

	/** Adds an internal request for an endpoint to the renderer. */
	TSharedRef<const Requests::FRequest> AddViewRequest(FSceneRenderer& Renderer, int32 ViewIndex, FName Endpoint, float Scale = 1.0f, FInstancedStruct Parameters = FInstancedStruct());

	/** Adds an internal request for an endpoint to the renderer, with a transform for all its texture outputs. */
	TSharedRef<const Requests::FRequest> AddViewRequest(FSceneRenderer& Renderer, int32 ViewIndex, FName Endpoint, const Requests::FOutputTransform& DefaultOutputTransform,
		FInstancedStruct Parameters = FInstancedStruct());

	/** The response to a request, or null if there's no request, or it wasn't answered or failed. */
	const Requests::FPendingResponse* GetResponse(const FSceneRenderer& Renderer, const TSharedPtr<const Requests::FRequest>& Request);

	/** The first texture of a response, or an invalid texture. */
	FScreenPassTexture GetTexture(const Requests::FPendingResponse* Response);

	/** The texture output of that name of a response, or an invalid texture. */
	FScreenPassTexture GetTexture(const Requests::FPendingResponse* Response, FName Output);

	/** Tells the view mode compositor the encoding of the view's final image. Called by post processing. */
	void SetOutputEncoding(const FViewInfo& View, EDisplayColorEncoding Encoding);

	/** Composes the view modes of all systems, listed in the cpp. */
	class FRenderTargetViewModeCompositor final : public IRenderTargetViewModeCompositor
	{
	public:
		virtual bool AddRequests(FSceneRenderer& Renderer) override;
		virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override;

		/** Composes all views into the view family's render target. Call at the end of the render's graph, before the broker finishes. */
		void ComposeViewFamily(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, FRDGTextureRef ViewFamilyTexture) const;

	private:
		friend void SetOutputEncoding(const FViewInfo& View, EDisplayColorEncoding Encoding);

		/** The systems' compositors with requests, composed in this order. */
		TArray<TUniquePtr<IRenderTargetViewModeCompositor>> Compositors;

		/** Per view, see SetOutputEncoding. Views without post processing keep the output device encoding. */
		TArray<EDisplayColorEncoding, TInlineAllocator<1>> OutputEncodings;
	};
	
	/** Draws Input into Output in grayscale, to show a view mode's colors over the scene. Input and Output share their encoding. */
	void AddDesaturatePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Input, const FScreenPassRenderTarget& Output);

	/**
	 * AddDisplayCompositePass of Source stretched over DestRect, clipped to Output's view rect so it can't draw over a neighboring view.
	 * DestRect is in texels of Output's texture.
	 */
	void AddClippedDisplayCompositePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Source, const FIntRect& DestRect,
		const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding, EDisplayCompositeFlags Flags);

	/**
	 * AddDrawCanvasPass whose canvas draws in texels relative to Output's view rect, matching the passes drawn into the view rect.
	 * By default, a canvas spreads the whole render target over its view rect.
	 */
	void AddDrawViewCanvasPass(FRDGBuilder& GraphBuilder, FRDGEventName&& PassName, const FViewInfo& View, const FScreenPassRenderTarget& Output,
		TFunction<void(FCanvas&)> Function);
}
