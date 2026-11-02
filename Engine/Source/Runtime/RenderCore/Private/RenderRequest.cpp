// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderRequest.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "HAL/PlatformTime.h"
#include "RenderingThread.h"

namespace UE::Renderer::Requests::Private
{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
	struct FRecentEndpoint
	{
		FEndpointAdvertisement Advertisement;
		double PublishTime = 0.0;
	};

	/** Endpoints no render offered for this long are forgotten. */
	static constexpr double RecentEndpointLifetimeSeconds = 10.0;

	static UE::FMutex RecentEndpointsMutex;
	/** By context and endpoint name. */
	static TMap<TPair<FName, FName>, FRecentEndpoint> RecentEndpoints;
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY

	void PublishOffers(TConstArrayView<FEndpointAdvertisement> Offers)
	{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		const double Now = FPlatformTime::Seconds();

		UE::TUniqueLock Lock(RecentEndpointsMutex);

		for (auto It = RecentEndpoints.CreateIterator(); It; ++It)
		{
			if (Now - It.Value().PublishTime > RecentEndpointLifetimeSeconds)
			{
				It.RemoveCurrent();
			}
		}

		for (const FEndpointAdvertisement& Offer : Offers)
		{
			FRecentEndpoint& Recent = RecentEndpoints.FindOrAdd({ Offer.Context, Offer.Endpoint });
			Recent.Advertisement = Offer;
			Recent.PublishTime = Now;
		}
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY
	}
} // UE::Renderer::Requests::Private

namespace UE::Renderer::Requests
{
	int32 FindEndpoints(TArray<FEndpointAdvertisement>& OutEndpoints)
	{
		OutEndpoints.Reset();
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		{
			UE::TUniqueLock Lock(Private::RecentEndpointsMutex);

			OutEndpoints.Reserve(Private::RecentEndpoints.Num());
			for (const TPair<TPair<FName, FName>, Private::FRecentEndpoint>& Recent : Private::RecentEndpoints)
			{
				OutEndpoints.Add(Recent.Value.Advertisement);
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
		ensureMsgf(Count > 0, TEXT("A request without responses in flight is never answered."));
		EmptyResponsePool();
		for (int32 Index = 0; Index < Count; Index++)
		{
			ResponsePool->Enqueue(FResponse());
		}
	}

	void FRequest::SetResponsePool(TArray<FResponse>&& PoolResponses)
	{
		ensureMsgf(!PoolResponses.IsEmpty(), TEXT("A request without responses in flight is never answered."));
		EmptyResponsePool();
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
} // UE::Renderer::Requests


