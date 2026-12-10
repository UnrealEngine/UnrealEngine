// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphBuilder.h"
#include "RenderRequest.h"
#include "Templates/UniquePtr.h"

class FSceneRenderer;

namespace UE::Renderer::Requests
{
	class FRequest;
	struct FEndpointOffer;
}

namespace UE::Renderer::RDGEndpoints
{
#if UE_RDG_SUPPORTS_OBSERVER
	/**
	 * Offers the resources the passes of a render write as the RDG.Texture.* and RDG.Buffer.* endpoints, see RDGEndpoints.h.
	 */
	class FResourceEndpointProvider final : public IRDGObserver
	{
	public:
		/** Null for hit proxy renders. */
		static TUniquePtr<FResourceEndpointProvider> Create(FSceneRenderer& Renderer);

		explicit FResourceEndpointProvider(FSceneRenderer& InRenderer);
		virtual ~FResourceEndpointProvider();

		void Begin(FRDGBuilder& GraphBuilder);
		void Finish(FRDGBuilder& GraphBuilder);

		virtual void OnPassAdded(FRDGBuilder& GraphBuilder, const FRDGPass& Pass) override;

	private:
		struct FResource
		{
			FName Endpoint;
			bool bTexture = true;

			TArray<const Requests::FRequest*, TInlineAllocator<2>> Requests;
			TBitArray<TInlineAllocator<1>> Answered;

			/** The last write. */
			int32 VersionCount = 0;
			FRDGTextureRef Texture = nullptr;
			FRDGBufferRef Buffer = nullptr;
		};

		void OnTextureWritten(FRDGBuilder& GraphBuilder, FRDGTextureRef Texture);
		void OnBufferWritten(FRDGBuilder& GraphBuilder, FRDGBufferRef Buffer);

		FResource& FindOrOfferResource(TMap<FString, int32>& ResourcesByName, FStringView Prefix, const TCHAR* Name, bool bTexture);
		void OnWritten(FRDGBuilder& GraphBuilder, FResource& Resource);
		void Respond(FRDGBuilder& GraphBuilder, const FResource& Resource, const Requests::FRequest& Request, int32 Version);

		FSceneRenderer& Renderer;
		FRDGBuilder* ObservedGraph = nullptr;

		TArray<FResource> Resources;

		/** Indices into Resources by RDG name. Keys compare ignoring case, like endpoint names do. */
		TMap<FString, int32> TextureResources;
		TMap<FString, int32> BufferResources;
	};
#else
	class FResourceEndpointProvider
	{
	public:
		static TUniquePtr<FResourceEndpointProvider> Create(FSceneRenderer& Renderer) { return nullptr; }
		void Begin(FRDGBuilder& GraphBuilder) {}
		void Finish(FRDGBuilder& GraphBuilder) {}
	};
#endif
}
