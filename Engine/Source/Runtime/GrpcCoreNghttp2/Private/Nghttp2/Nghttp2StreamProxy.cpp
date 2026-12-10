// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nghttp2/Nghttp2StreamProxy.h"
#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "Nghttp2/Nghttp2Connection.h"
#include "Nghttp2/Nghttp2Stream.h"
#include "Nghttp2/Nghttp2Transport.h"
#include "Threading/GrpcPumpHost.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{

TSharedRef<FNghttp2StreamProxy> FNghttp2StreamProxy::Start(
	const TSharedRef<FNghttp2Transport>& Transport,
	const TSharedRef<IGrpcPumpHost>& TransportHost,
	const TSharedRef<IGrpcExecutionContext>& CompletionContext,
	const FString& Authority, const FString& Scheme, const FString& Path, const FGrpcMetadata& RequestHeaders)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	TSharedRef<FNghttp2StreamProxy> Proxy = MakeShareable(new FNghttp2StreamProxy(TransportHost, CompletionContext));
	TWeakPtr<FNghttp2StreamProxy> WeakProxy = Proxy;
	TWeakPtr<FNghttp2Transport> WeakTransport = Transport;
	TSharedRef<IGrpcExecutionContext> Context = CompletionContext;

	// Posted with a dropped path: a stopped transport thread refuses the command at once (destroyed here, on
	// the caller) or drops it unrun at its end. The proxy then closes with Unavailable instead of stranding the
	// call (and leaking the call state <-> proxy cycle). Always posted, never inline: the caller binds its
	// delegates after Start returns.
	TSharedRef<FTransportSide, ESPMode::ThreadSafe> LocalSide = Proxy->Side;
	TWeakPtr<IGrpcPumpHost> WeakHost = TransportHost; // weak: queued work must not keep the transport thread alive
	TUniqueFunction<void(FTransportSide&)> StartCommand =
		[WeakTransport, WeakProxy, WeakHost, Context, Authority, Scheme, Path, RequestHeaders](FTransportSide& Side)
		{
			TSharedPtr<FNghttp2Transport> PinnedTransport = WeakTransport.Pin();
			if (!PinnedTransport.IsValid())
			{
				// Transport released before the stream could start: the RPC never reached the server.
				ForwardClosed(WeakProxy, Context, EGrpcStatus::Unavailable, FGrpcMetadata());
				return;
			}
			TSharedRef<FNghttp2Stream> Real = PinnedTransport->StartStreamOnOwningThread(Authority, Scheme, Path, RequestHeaders);
			Side.Stream = Real;
			BindForwarders(*Real, WeakProxy, Context, WeakHost);
			if (!Real->IsOpen())
			{
				// Closed synchronously inside StartStream (before the forwarders were bound).
				ForwardClosed(WeakProxy, Context, EGrpcStatus::Unavailable, FGrpcMetadata());
			}
		};
	TransportHost->Post(UE::Grpc::Private::MakeContextTask(
		[LocalSide, StartCommand = MoveTemp(StartCommand)]() mutable
		{
			StartCommand(*LocalSide);
		},
		[WeakProxy, Context]()
		{
			PostClosed(WeakProxy, Context, EGrpcStatus::Unavailable, FGrpcMetadata());
		}));
	return Proxy;
}

FNghttp2StreamProxy::FNghttp2StreamProxy(const TSharedRef<IGrpcPumpHost>& InTransportHost, const TSharedRef<IGrpcExecutionContext>& InCompletionContext)
	: Side(MakeShared<FTransportSide, ESPMode::ThreadSafe>())
	, TransportHost(InTransportHost)
	, CompletionContext(InCompletionContext)
{
}

FNghttp2StreamProxy::~FNghttp2StreamProxy() = default;

void FNghttp2StreamProxy::PostCommand(TUniqueFunction<void(FTransportSide&)> Command)
{
	TSharedRef<FTransportSide, ESPMode::ThreadSafe> LocalSide = Side;
	TransportHost->Post([LocalSide, Command = MoveTemp(Command)]() mutable
	{
		Command(*LocalSide);
	});
}

bool FNghttp2StreamProxy::SendMessage(TArrayView<const uint8> FramedBytes)
{
	return SendMessage(TArray<uint8>(FramedBytes.GetData(), FramedBytes.Num()));
}

bool FNghttp2StreamProxy::SendMessage(TArray<uint8>&& FramedBytes)
{
	if (!bOpen.load(std::memory_order_acquire) || bWritesDone.load(std::memory_order_acquire) || bCancelRequested.load(std::memory_order_acquire))
	{
		return false;
	}
	PostCommand([Bytes = MoveTemp(FramedBytes)](FTransportSide& InSide) mutable
	{
		if (InSide.Stream.IsValid())
		{
			InSide.Stream->SendMessage(MoveTemp(Bytes));
		}
	});
	return true;
}

void FNghttp2StreamProxy::SendWritesDone()
{
	if (bWritesDone.exchange(true, std::memory_order_acq_rel))
	{
		return;
	}
	PostCommand([](FTransportSide& InSide)
	{
		if (InSide.Stream.IsValid())
		{
			InSide.Stream->SendWritesDone();
		}
	});
}

void FNghttp2StreamProxy::Cancel()
{
	if (bClosed.load(std::memory_order_acquire) || bCancelRequested.exchange(true, std::memory_order_acq_rel))
	{
		return;
	}
	// The real stream ignores a cancel after its close; then the close already on its way wins.
	PostCommand([](FTransportSide& InSide)
	{
		if (InSide.Stream.IsValid())
		{
			InSide.Stream->Cancel();
		}
	});
}

void FNghttp2StreamProxy::BindForwarders(FNghttp2Stream& Real, const TWeakPtr<FNghttp2StreamProxy>& WeakProxy, const TSharedRef<IGrpcExecutionContext>& Context, const TWeakPtr<IGrpcPumpHost>& WeakHost)
{
	Real.OnHeaders().BindLambda([WeakProxy, Context](const FGrpcMetadata& Headers)
	{
		if (Context->IsCurrent())
		{
			if (TSharedPtr<FNghttp2StreamProxy> Proxy = WeakProxy.Pin())
			{
				Proxy->DeliverHeaders(Headers);
			}
			return;
		}
		Context->Post([WeakProxy, Headers]()
		{
			if (TSharedPtr<FNghttp2StreamProxy> Proxy = WeakProxy.Pin())
			{
				Proxy->DeliverHeaders(Headers);
			}
		});
	});

	// The delegate is owned by Real and only runs while Real executes it, so the raw pointer is valid there.
	FNghttp2Stream* RealPtr = &Real;
	// Bytes delivered (or dropped) on the completion context and not yet acknowledged on the transport thread. Acks
	// are coalesced per stream: the delivery that raises the count from zero posts one ack task, and that task takes
	// everything added until it runs. Every delivery adds exactly its chunk size, so the consumed total is the same
	// as one ack per chunk; a delivery that adds after the task took the count sees zero and posts a new one.
	TSharedRef<std::atomic<int64>, ESPMode::ThreadSafe> UnackedBytes = MakeShared<std::atomic<int64>, ESPMode::ThreadSafe>(0);
	Real.OnMessageBytes().BindLambda([WeakProxy, Context, WeakHost, RealPtr, UnackedBytes](TArrayView<const uint8> Chunk)
	{
		if (Context->IsCurrent())
		{
			// Delivered inline: the connection acknowledges the chunk when this returns.
			if (TSharedPtr<FNghttp2StreamProxy> Proxy = WeakProxy.Pin())
			{
				Proxy->DeliverBytes(Chunk);
			}
			return;
		}
		// Receive backpressure: the chunk keeps counting against the stream and connection windows until the
		// completion context delivered it (or dropped it); then a posted ack consumes it on the transport thread.
		// A completion context that stops draining (game-thread hitch) therefore caps the bytes queued for it at
		// the stream window instead of letting the peer fill memory. The ack runs whether or not the bytes reached
		// a handler (proxy gone, cancelled, closed): the connection window must never leak.
		RealPtr->DeferConsume();
		TFunction<void()> Ack = [WeakHost, Owner = RealPtr->GetOwnerConnection(), StreamId = RealPtr->GetStreamId(), NumBytes = Chunk.Num(), UnackedBytes]()
		{
			if (UnackedBytes->fetch_add(NumBytes, std::memory_order_acq_rel) != 0)
			{
				return; // an ack task is already queued and will take these bytes too
			}
			TSharedPtr<IGrpcPumpHost> Host = WeakHost.Pin();
			if (!Host.IsValid())
			{
				return; // the transport is gone, and with it the connection
			}
			Host->Post([Owner, StreamId, UnackedBytes]()
			{
				const int64 Total = UnackedBytes->exchange(0, std::memory_order_acq_rel);
				if (TSharedPtr<FNghttp2Connection, ESPMode::ThreadSafe> Connection = Owner.Pin())
				{
					// At most the stream window (the peer cannot send past unacknowledged bytes), so it fits int32.
					Connection->ConsumeReceivedBytes(StreamId, (int32)FMath::Min<int64>(Total, MAX_int32));
				}
			});
		};
		// The chunk points into the connection's receive buffer: copy it for the other thread.
		Context->Post(UE::Grpc::Private::MakeContextTask(
			[WeakProxy, Ack, Bytes = TArray<uint8>(Chunk.GetData(), Chunk.Num())]()
			{
				if (TSharedPtr<FNghttp2StreamProxy> Proxy = WeakProxy.Pin())
				{
					Proxy->DeliverBytes(Bytes);
				}
				Ack();
			},
			[Ack]()
			{
				Ack(); // the context dropped the delivery (it shut down): still release the window
			}));
	});

	Real.OnClosed().BindLambda([WeakProxy, Context](EGrpcStatus Status, const FGrpcMetadata& Trailers)
	{
		ForwardClosed(WeakProxy, Context, Status, Trailers);
	});
}

void FNghttp2StreamProxy::ForwardClosed(const TWeakPtr<FNghttp2StreamProxy>& WeakProxy, const TSharedRef<IGrpcExecutionContext>& Context, EGrpcStatus Status, const FGrpcMetadata& Trailers)
{
	if (Context->IsCurrent())
	{
		if (TSharedPtr<FNghttp2StreamProxy> Proxy = WeakProxy.Pin())
		{
			Proxy->DeliverClosed(Status, Trailers);
		}
		return;
	}
	PostClosed(WeakProxy, Context, Status, Trailers);
}

void FNghttp2StreamProxy::PostClosed(const TWeakPtr<FNghttp2StreamProxy>& WeakProxy, const TSharedRef<IGrpcExecutionContext>& Context, EGrpcStatus Status, const FGrpcMetadata& Trailers)
{
	auto Deliver = [WeakProxy, Status, Trailers]()
	{
		if (TSharedPtr<FNghttp2StreamProxy> Proxy = WeakProxy.Pin())
		{
			Proxy->DeliverClosed(Status, Trailers);
		}
	};
	TSharedRef<IGrpcExecutionContext> GameContext = GetGameThreadExecutionContext();
	const bool bGameContext = &Context.Get() == &GameContext.Get();
	// Dropped by the completion context (it stopped or shut down): it will never run anything for this call
	// again, so the game-thread context may deliver the close; if that one refuses too, deliver here.
	Context->Post(UE::Grpc::Private::MakeContextTask(Deliver,
		[Deliver, GameContext, bGameContext]()
		{
			if (bGameContext)
			{
				Deliver();
				return;
			}
			GameContext->Post(UE::Grpc::Private::MakeContextTask(Deliver, Deliver));
		}));
}

void FNghttp2StreamProxy::DeliverHeaders(const FGrpcMetadata& Headers)
{
	// After Cancel() nothing but the close is delivered (events already posted before it are dropped).
	if (bClosed.load(std::memory_order_acquire) || bCancelRequested.load(std::memory_order_acquire))
	{
		return;
	}
	OnHeadersDelegate.ExecuteIfBound(Headers);
}

void FNghttp2StreamProxy::DeliverBytes(TArrayView<const uint8> Bytes)
{
	if (bClosed.load(std::memory_order_acquire) || bCancelRequested.load(std::memory_order_acquire))
	{
		return;
	}
	OnMessageBytesDelegate.ExecuteIfBound(Bytes);
}

void FNghttp2StreamProxy::DeliverClosed(EGrpcStatus Status, const FGrpcMetadata& Trailers)
{
	// The caller holds a strong reference, so the handler may release the call's last reference to us.
	if (bClosed.exchange(true, std::memory_order_acq_rel))
	{
		return;
	}
	bOpen.store(false, std::memory_order_release);
	if (bCancelRequested.load(std::memory_order_acquire))
	{
		// Cancel() won over a close (or data) that was already on its way: report it as cancelled, as
		// GameThread mode does once Cancel() returned.
		OnClosedDelegate.ExecuteIfBound(EGrpcStatus::Cancelled, FGrpcMetadata());
		return;
	}
	OnClosedDelegate.ExecuteIfBound(Status, Trailers);
}

} // namespace UE::Grpc::Nghttp2
