// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderRequest.h"

#include "Containers/Set.h"
#include "DynamicRHI.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "RHI.h"
#include "RenderingThread.h"

namespace UE::Renderer::Requests::Private
{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
	/** The listings ListEndpoints started. Only touched on the rendering thread, which also broadcasts the frame delegates. */
	class FEndpointDiscovery
	{
	public:
		~FEndpointDiscovery()
		{
			// Listings no frame finished before exit resolve empty: a broken promise asserts.
			for (FListing& Listing : PendingListings)
			{
				Listing.Promise.SetValue({});
			}
			for (FListing& Listing : GatheringListings)
			{
				Listing.Promise.SetValue({});
			}
		}

		void AddListing(TPromise<TArray<FEndpointAdvertisement>>&& Promise, ERenderEndpointAccess MostPrivate)
		{
			check(IsInRenderingThread());

			if (!BeginFrameHandle.IsValid())
			{
				BeginFrameHandle = FCoreDelegates::OnBeginFrameRT.AddRaw(this, &FEndpointDiscovery::BeginFrame);
				FCoreDelegates::OnEndFrameRT.AddRaw(this, &FEndpointDiscovery::EndFrame);
			}

			// Waits for the next frame, so the listing covers all of its renders.
			PendingListings.Add({ MoveTemp(Promise), MostPrivate });
		}

		void AddOffers(FName Context, TArray<FEndpointOffer>&& Offers)
		{
			check(IsInRenderingThread());

			if (!bGathering)
			{
				return;
			}

			for (FEndpointOffer& Offer : Offers)
			{
				// Several renders of a context, e.g. one per view family, offer many of the same endpoints.
				bool bAlreadyGathered = false;
				GatheredEndpoints.Add({ Context, Offer.EndpointName }, &bAlreadyGathered);
				if (!bAlreadyGathered)
				{
					FEndpointAdvertisement& Advertisement = Gathered.AddDefaulted_GetRef();
					static_cast<FEndpointOffer&>(Advertisement) = MoveTemp(Offer);
					Advertisement.Context = Context;
				}
			}
		}

		bool IsGathering() const
		{
			return bGathering;
		}

	private:
		struct FListing
		{
			TPromise<TArray<FEndpointAdvertisement>> Promise;
			ERenderEndpointAccess MostPrivate = ERenderEndpointAccess::Public;
		};

		void BeginFrame()
		{
			GatheringListings.Append(MoveTemp(PendingListings));
			PendingListings.Reset();
			bGathering = !GatheringListings.IsEmpty();
		}

		void EndFrame()
		{
			if (!bGathering)
			{
				return;
			}

			for (FListing& Listing : GatheringListings)
			{
				TArray<FEndpointAdvertisement> Endpoints;
				for (const FEndpointAdvertisement& Advertisement : Gathered)
				{
					if (Advertisement.Access <= Listing.MostPrivate)
					{
						Endpoints.Add(Advertisement);
					}
				}
				Listing.Promise.SetValue(MoveTemp(Endpoints));
			}

			GatheringListings.Reset();
			Gathered.Reset();
			GatheredEndpoints.Reset();
			bGathering = false;
		}

		TArray<FListing> PendingListings;
		TArray<FListing> GatheringListings;

		/** The endpoints this frame's renders offered, while gathering. */
		TArray<FEndpointAdvertisement> Gathered;
		TSet<TPair<FName, FName>> GatheredEndpoints;

		bool bGathering = false;
		FDelegateHandle BeginFrameHandle;
	};

	static FEndpointDiscovery GEndpointDiscovery;

	bool IsGatheringEndpoints()
	{
		check(IsInParallelRenderingThread());
		return GEndpointDiscovery.IsGathering();
	}
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY

	void PublishOffers(FName Context, TArray<FEndpointOffer>&& Offers)
	{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		GEndpointDiscovery.AddOffers(Context, MoveTemp(Offers));
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY
	}
} // UE::Renderer::Requests::Private

namespace UE::Renderer::Requests
{
	FOutputResourceBudget::FOutputResourceBudget(uint64 InMaxBytes)
		: LimitBytes(InMaxBytes)
	{
	}

	bool FOutputResourceBudget::TryReserve(uint64 Bytes, uint64 ResponseBytes, FText& OutReason)
	{
		check(IsInRenderingThread());
		const uint64 MaxBytes = GetMaxBytes();
		if (MaxBytes == 0 || UsedBytes > MaxBytes || Bytes > MaxBytes - UsedBytes)
		{
			OutReason = FText::FromString(FString::Printf(
				TEXT("Retained output estimated-byte limit reached: requested %llu bytes, current use %llu bytes, configured limit %llu bytes. %s"),
				Bytes, UsedBytes, MaxBytes,
				MaxBytes == 0 || ResponseBytes > MaxBytes || Bytes > MaxBytes - ResponseBytes
					? TEXT("This charge exceeds the total allowance; waiting cannot admit it.")
					: TEXT("Capacity may become available after retained responses retire.")));
			return false;
		}
		UsedBytes += Bytes;
		return true;
	}

	void FOutputResourceBudget::Release(uint64 Bytes)
	{
		check(IsInRenderingThread());
		check(Bytes <= UsedBytes);
		UsedBytes -= Bytes;
	}

	bool FOutputResourceBudget::EstimateTextureBytes(const FRHITextureDesc& Desc, uint64& OutBytes)
	{
		OutBytes = 0;
		if (!Desc.IsValid())
		{
			return false;
		}
		uint64 PerGpuBytes = GDynamicRHI ? RHICalcTexturePlatformSize(Desc).Size : 0;
		if (PerGpuBytes == 0)
		{
			PerGpuBytes = Desc.CalcMemorySizeEstimate();
		}
		if (PerGpuBytes == 0)
		{
			return false;
		}
		const uint32 NumGPUs = FMath::Max<uint32>(FPlatformMath::CountBits(Desc.GPUMask.GetNative()), 1u);
		if (PerGpuBytes > MAX_uint64 / NumGPUs)
		{
			return false;
		}
		OutBytes = PerGpuBytes * NumGPUs;
		return true;
	}

	FOutputResourceReservation::FOutputResourceReservation(TSharedRef<FOutputResourceBudget, ESPMode::ThreadSafe> InBudget)
		: Budget(MoveTemp(InBudget))
	{
	}

	FOutputResourceReservation::~FOutputResourceReservation()
	{
		if (IsInRenderingThread())
		{
			Budget->Release(ReservedBytes);
		}
		else
		{
			// Unread responses may be destroyed on the client's thread.
			ENQUEUE_RENDER_COMMAND(RetireRenderOutputReservation)([RetainedBudget = Budget, Bytes = ReservedBytes](FRHICommandListImmediate&)
			{
				RetainedBudget->Release(Bytes);
			});
		}
	}

	bool FOutputResourceReservation::TryAdd(uint64 Bytes, FText& OutReason)
	{
		if (!Budget->TryReserve(Bytes, ReservedBytes, OutReason))
		{
			return false;
		}
		ReservedBytes += Bytes;
		return true;
	}

	TFuture<TArray<FEndpointAdvertisement>> ListEndpoints(ERenderEndpointAccess MostPrivate)
	{
#if UE_WITH_RENDER_ENDPOINT_DISCOVERY
		if (FApp::CanEverRender())
		{
			TPromise<TArray<FEndpointAdvertisement>> Promise;
			TFuture<TArray<FEndpointAdvertisement>> Future = Promise.GetFuture();
			ENQUEUE_RENDER_COMMAND(ListRenderEndpoints)([Promise = MoveTemp(Promise), MostPrivate](FRHICommandListImmediate&) mutable
			{
				Private::GEndpointDiscovery.AddListing(MoveTemp(Promise), MostPrivate);
			});
			return Future;
		}
#endif // UE_WITH_RENDER_ENDPOINT_DISCOVERY
		return MakeFulfilledPromise<TArray<FEndpointAdvertisement>>().GetFuture();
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


