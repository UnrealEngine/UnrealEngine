// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderRequest.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "RenderingThread.h"

namespace UE::Renderer::Requests::Private
{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
	static UE::FMutex RecentEndpointsMutex;
	/** The endpoints the last render of each context offered, by context. */
	static TMap<FName, TArray<FEndpointOffer>> RecentEndpoints;
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY

	void PublishOffers(FName Context, TArray<FEndpointOffer>&& Offers)
	{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		TArray<FEndpointOffer> PreviousOffers;
		UE::TUniqueLock Lock(RecentEndpointsMutex);
		TArray<FEndpointOffer>& ContextOffers = RecentEndpoints.FindOrAdd(Context);
		PreviousOffers = MoveTemp(ContextOffers);
		ContextOffers = MoveTemp(Offers);
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY
	}
} // UE::Renderer::Requests::Private

namespace UE::Renderer::Requests
{
	int32 FindEndpoints(TArray<FEndpointAdvertisement>& OutEndpoints, ERenderEndpointAccess MostPrivate)
	{
		OutEndpoints.Reset();
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		UE::TUniqueLock Lock(Private::RecentEndpointsMutex);

		for (const TPair<FName, TArray<FEndpointOffer>>& ContextOffers : Private::RecentEndpoints)
		{
			for (const FEndpointOffer& Offer : ContextOffers.Value)
			{
				if (Offer.Access <= MostPrivate)
				{
					FEndpointAdvertisement& Advertisement = OutEndpoints.AddDefaulted_GetRef();
					static_cast<FEndpointOffer&>(Advertisement) = Offer;
					Advertisement.Context = ContextOffers.Key;
				}
			}
		}
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY
		return OutEndpoints.Num();
	}
	
	FResponseHandle& FResponseHandle::operator=(FResponseHandle&& Other)
	{
		if (this != &Other)
		{
			RecycleResponse();
			Pool = MoveTemp(Other.Pool);
			Response = MoveTemp(Other.Response);
			Other.Response.Reset();
		}
		return *this;
	}

	FResponseHandle::~FResponseHandle()
	{
		RecycleResponse();
	}

	void FResponseHandle::RecycleResponse()
	{
		if (Response.IsSet() && Pool)
		{
			// The renderer takes responses from the pool on the rendering thread, so pushing on the rendering thread enforces order on the client's earlier
			// commands that read the textures, finishing them before any render that writes them again.
			ENQUEUE_RENDER_COMMAND(RecycleRenderResponse)([ResponsePool = Pool.ToSharedRef(), Recycled = MoveTemp(Response.GetValue())](FRHICommandListImmediate&) mutable
			{
				// Only the client's textures go back: renderer-owned ones are released, so the next render allocates its own.
				FResponse Entry;
				for (FResponseTexture& Texture : Recycled.Textures)
				{
					if (!Texture.bRendererOwned)
					{
						Entry.Textures.Add({ Texture.Name, MoveTemp(Texture.Texture) });
					}
				}
				ResponsePool->Enqueue(MoveTemp(Entry));
			});
		}
		Response.Reset();
		Pool.Reset();
	}

	FResponseHandle FRequest::DequeueResponse() const
	{
		TOptional<FResponse> Response = Responses->Dequeue();
		if (!Response.IsSet())
		{
			return FResponseHandle();
		}
		return FResponseHandle(ResponsePool.ToSharedPtr(), MoveTemp(Response.GetValue()));
	}

	FRequest::FRequest()
	{
		CreateDefaultResponsePool();
	}

	void FRequest::CreateDefaultResponsePool(int32 Count)
	{
		EmptyResponsePool();
		bHasResponsePool = Count > 0;
		for (int32 Index = 0; Index < Count; Index++)
		{
			ResponsePool->Enqueue(FResponse());
		}
	}

	void FRequest::SetResponsePool(TArray<FResponse>&& PoolResponses)
	{
		EmptyResponsePool();
		bHasResponsePool = !PoolResponses.IsEmpty();
		for (FResponse& Response : PoolResponses)
		{
			ResponsePool->Enqueue(MoveTemp(Response));
		}
	}

	void FRequest::EmptyResponsePool()
	{
		while (ResponsePool->Dequeue())
		{
		}
	}

	void Private::EnqueueResponse(const FRequest& Request, FResponse&& Response)
	{
		// Never dropped: the response holds a pool entry, and the pool's size already bounds the queue.
		Request.Responses->Enqueue(MoveTemp(Response));
	}

	TOptional<FResponse> Private::TakePoolEntry(const FRequest& Request)
	{
		return Request.ResponsePool->Dequeue();
	}

	bool Private::HasResponsePool(const FRequest& Request)
	{
		return Request.bHasResponsePool;
	}
} // UE::Renderer::Requests


