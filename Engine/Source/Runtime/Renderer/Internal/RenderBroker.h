// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "RenderGraphDefinitions.h"
#include "RenderGraphResources.h"
#include "RenderRequest.h"
#include "SceneRenderingAllocator.h"
#include "ScreenPass.h"

class FRDGBuilder;
class FSceneView;
class FSceneViewFamily;

namespace UE::Renderer::Requests
{
	/** An endpoint a producer offers for a view for a frame. */
	struct FEndpointOffer
	{
		FName EndpointName;

		/** Type of FRequest::Parameters the endpoint takes, or null if it takes none. */
		const UScriptStruct* ParametersType = nullptr;

		/** The one that clients who don't know the endpoint's outputs are most likely to want. None means the output returned without a name. */
		FName PrimaryOutput;

		/**
		 * What the endpoint provides and what its outputs and data represents. Consider keeping the text in a static rather than rebuilding it per offer.
		 */
		FText Description;
	};

	struct FProducedTexture
	{
		FName Name;

		/** ViewRect is the region covering the view, or with bTransformApplied, the drawn output. Empty means the whole texture. */
		FScreenPassTexture Texture;

		/**
		 * Set when the producer applied the output's transform itself, via FBroker::MapOutputTexture. Required when rendering into a request's texture directly.
		 */
		bool bTransformApplied = false;
	};

	struct FResponseBuilder
	{
		EResultCode ResultCode = EResultCode::Ok;

		TArray<FProducedTexture, TInlineAllocator<1>> Textures;
		TArray<TPair<FName, FRDGBufferRef>, TInlineAllocator<1>> Buffers;

		FInstancedStruct Data;
	};

	struct FOutputTextureMapping
	{
		/**
		 * The texture to write, and in ViewRect, exactly the pixels to write. Pixels outside the ViewRect must not be touched.
		 */
		FScreenPassRenderTarget Output;

		/** The Input passed to MapOutputTexture, with Rect cropped to the pixels that are actually used in the output. */
		FScreenPassTextureViewport Input;

		/**
		 * Maps texel positions in Output to texel positions in Input.
		 */
		FScreenTransform OutputToInput;
	};

	/**
	 * Matches requests made to a scene renderer to the responses of its producers.
	 */
	class FBroker
	{
	public:
		/** The broker of the render the view belongs to. */
		static RENDERER_API FBroker& Get(const FSceneView& View);

		/**
		 * Advertises an endpoint for a view this frame and retrieves the requests for it. 
		 * Each endpoint must be offered no more than once per view.
		 */
		RENDERER_API TConstArrayView<const FRequest*> Offer(const FSceneView& View, const FEndpointOffer& EndpointOffer);

		/**
		 * Like Offer, but returns only the first request, or nullptr. Any other requests are answered with result code Limited
		 * and the first request's outputs, drawn into their own targets.
		 */
		RENDERER_API const FRequest* OfferOne(const FSceneView& View, const FEndpointOffer& EndpointOffer);

		/**
		 * Answers a request returned by Offer. Each received request must be answered once (per frame).
		 *
		 * Don't write to the response's textures or buffers after calling Respond. The broker may hand them to the client without
		 * a copy, so later passes in the graph would change what the client receives.
		 */
		RENDERER_API void Respond(FRDGBuilder& GraphBuilder, const FRequest& Request, FResponseBuilder&& Response);

		/**
		 * For producers that apply an output's transform themselves, e.g. to render only the cropped region at the output size.
		 * This is optional, but more efficient: producers that don't call it return the full output texture and the broker will crop, scale and copy it.
		 *
		 * Input:      the output as the producer would render it without a transform. Extent is the size of the texture it
		 *             would render into, Rect the region covering the view, e.g. `FScreenPassTextureViewport(SceneColor)` or
		 *             `FScreenPassTextureViewport(Extent, View.ViewRect)`. Only the geometry is used, so no texture needs to
		 *             exist. The request's crop fractions are relative to Input.Rect.
		 * OutputDesc: the texture the producer would create for the output: format, flags and clear value; Extent is
		 *             ignored. The request's texture is used if it can be written that way and holds the same kind of
		 *             values; otherwise a texture is created from OutputDesc at the size of the output,
		 *             and Respond copies it into the request's texture, if any.
		 * OutMapping:  return value. Where to write the output, and what to show in it; see FOutputTextureMapping.
		 *
		 * The producer then writes every pixel of OutMapping.Output.ViewRect and nothing else, e.g. with `FScreenPassTextureViewport(Mapping.Output)`.
		 * Return it with `Response.Textures.Add({ Output, Mapping.Output, true })`.
		 *
		 * Returns false if the request can't be served this way, e.g. transform is invalid.
		 * The request has then been automatically failed, don't Respond or Fail it.
		 */
		RENDERER_API bool MapOutputTexture(FRDGBuilder& GraphBuilder, const FRequest& Request, FName Output, const FScreenPassTextureViewport& Input,
			const FRDGTextureDesc& OutputDesc, FOutputTextureMapping& OutMapping);

		RENDERER_API void Fail(const FRequest& Request, EResultCode ResultCode, FText Reason);

		explicit FBroker(const FSceneViewFamily& InViewFamily);

		/**
		 * Responds to requests that were unanswered, queues each response for consumption and publishes the endpoints offered this frame.
		 */
		void Finish();

		UE_NONCOPYABLE(FBroker);

	private:
		enum class ESlotState : uint8
		{
			Pending,
			Offered,
			Answered,

			/** A request OfferOne didn't return, answered with the served request's response. */
			Limited,

			/** A request whose response pool was empty. */
			Skipped,
		};

		struct FSlot
		{
			explicit FSlot(const TSharedRef<const FRequest>& InRequest)
				: Request(InRequest)
			{
			}

			/** Kept alive until the request is answered. */
			TSharedRef<const FRequest> Request;

			/** The output that None transform keys and unnamed pool textures are for, as offered. */
			FName PrimaryOutput;

			/** The textures of the response taken from the request's response pool, which the outputs are drawn into. */
			TArray<FResponseTexture, TInlineAllocator<1>> PoolTextures;

			/** Whether a response was taken from the request's response pool, which the slot's response then returns. */
			bool bHasPoolEntry = false;

			/** The transforms MapOutputTexture applied, by output, for the response. */
			TArray<TPair<FName, FOutputTransform>, TInlineAllocator<1>> AppliedTransforms;

			/** For a limited slot, the slot that was served. */
			int32 ServedSlot = INDEX_NONE;
			ESlotState State = ESlotState::Pending;
			FResponse Response;
		};

		/** With bOnlyFirst, the requests after the first get its response with Limited and are not returned. */
		TConstArrayView<const FRequest*> OfferEndpoint(const FSceneView& View, const FEndpointOffer& EndpointOffer, bool bOnlyFirst);
		FSlot* FindSlot(const FRequest& Request);
		/** Takes a response from the request's response pool, once. Returns false if the pool is empty. */
		static bool TakePoolEntry(FSlot& Slot);
		/** Builds a slot's response from a producer's: applies the request's output transform and writes its targets. */
		void AnswerSlot(FRDGBuilder& GraphBuilder, FSlot& Slot, const FResponseBuilder& Response);
		void FailSlot(FSlot& Slot, EResultCode ResultCode, FText Reason);

		/**
		 * Registers the request's texture for an output, if any, and resolves the viewport to draw into. Fails the slot and
		 * returns false if the viewport is invalid.
		 */
		bool ResolveViewport(FRDGBuilder& GraphBuilder, FSlot& Slot, FName Output, const FOutputTransform& Transform, const TRefCountPtr<IPooledRenderTarget>& PoolTexture,
			FRDGTextureRef& OutTexture, FIntRect& OutViewport);

		const FSceneViewFamily& ViewFamily;

		/** Set by Finish: producers can no longer offer. */
		bool bFinished = false;

		/** One per request. */
		TArray<FSlot, SceneRenderingAllocator> Slots;

#if UE_WITH_RENDER_ENDPOINT_DISCOVERY || DO_CHECK
		/** Each offer, by endpoint and view index: published for discovery, and catches a second offer of an endpoint for the same view. */
		TMap<TPair<FName, int32>, FEndpointOffer, SceneRenderingSetAllocator> Offers;
#endif

		/**
		 * The requests each Offer returned, as consecutive ranges that callers hold views into until the end of the render.
		 * A request is offered at most once, so reserving one entry per slot up front means it never reallocates.
		 */
		TArray<const FRequest*, SceneRenderingAllocator> OfferedRequests;
	};
}
