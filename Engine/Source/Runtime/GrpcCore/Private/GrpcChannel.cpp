// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcChannel.h"
#include "GrpcCore/GrpcCalls.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "GrpcCore/GrpcCallOptions.h"
#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcTransportRegistry.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::Grpc
{
namespace
{
// Stands in for a transport when no backend matches FGrpcChannelParams::BackendName: every stream closes with
// Unavailable on the game-thread context (the default completion context), after the call bound its delegates (when the
// context drops the close task after shutdown, the close runs before the call binds OnClosed: FORT-1200691).
// Touched only on that context.
class FGrpcUnavailableStream final : public IGrpcClientStream
{
public:
	explicit FGrpcUnavailableStream(const FString& InMessage)
		: Message(InMessage)
	{
	}

	virtual FOnHeaders& OnHeaders() override { return OnHeadersDelegate; }
	virtual FOnMessageBytes& OnMessageBytes() override { return OnMessageBytesDelegate; }
	virtual FOnClosed& OnClosed() override { return OnClosedDelegate; }
	using IGrpcClientStream::SendMessage;
	virtual bool SendMessage(TArrayView<const uint8> /*FramedBytes*/) override { return false; }
	virtual void SendWritesDone() override {}
	virtual void Cancel() override { Close(EGrpcStatus::Cancelled, FString()); }
	virtual bool IsOpen() const override { return !bClosed; }

	void CloseUnavailable() { Close(EGrpcStatus::Unavailable, Message); }

private:
	void Close(EGrpcStatus Status, const FString& InMessage)
	{
		if (bClosed)
		{
			return;
		}
		bClosed = true;
		FGrpcMetadata Trailers;
		Trailers.Set(Header_GrpcStatus, FString::FromInt(static_cast<int32>(Status)));
		if (!InMessage.IsEmpty())
		{
			Trailers.Set(Header_GrpcMessage, PercentEncodeGrpcMessage(InMessage));
		}
		OnClosedDelegate.ExecuteIfBound(Status, Trailers);
	}

	FString Message;
	FOnHeaders OnHeadersDelegate;
	FOnMessageBytes OnMessageBytesDelegate;
	FOnClosed OnClosedDelegate;
	bool bClosed = false;
};

class FGrpcUnavailableTransport final : public IGrpcTransport
{
public:
	explicit FGrpcUnavailableTransport(const FString& InMessage)
		: Message(InMessage)
	{
	}

	virtual FString GetBackendName() const override { return TEXT("unavailable"); }
	virtual TSharedRef<IGrpcClientStream> StartStream(const FString& /*Authority*/, const FString& /*Scheme*/, const FString& /*Path*/, const FGrpcMetadata& /*RequestHeaders*/) override
	{
		TSharedRef<FGrpcUnavailableStream> Stream = MakeShared<FGrpcUnavailableStream>(Message);
		// Posted: the call binds its delegates after StartStream returns. If the context drops the task (after
		// shutdown), close the stream anyway so it does not stay open. That close runs before the call binds
		// OnClosed, so the call is not notified yet (FORT-1200691).
		GetGameThreadExecutionContext()->Post(UE::Grpc::Private::MakeContextTask(
			[Stream]() { Stream->CloseUnavailable(); },
			[Stream]() { Stream->CloseUnavailable(); }));
		return Stream;
	}
	virtual EGrpcConnectivityState GetConnectivityState() const override { return EGrpcConnectivityState::Shutdown; }
	virtual FOnConnectivityStateChanged& OnConnectivityStateChanged() override { return ConnectivityStateChangedDelegate; }
	// Never becomes Ready: WaitForReady resolves false at once.
	virtual bool ConnectIfIdle(const FString& /*Authority*/, const FString& /*Scheme*/) override { return false; }
	virtual EGrpcThreadPolicy GetThreadPolicy() const override { return EGrpcThreadPolicy::GameThread; }

private:
	FString Message;
	FOnConnectivityStateChanged ConnectivityStateChangedDelegate; // never broadcast
};
}

FGrpcChannel::FGrpcChannel(const FString& InAuthority, TSharedRef<IGrpcTransport> InTransport, const FGrpcChannelParams& InParams)
	: Authority(InAuthority)
	, Transport(InTransport)
	, Params(InParams)
{
}

TSharedRef<FGrpcChannel> FGrpcChannel::Create(const FString& Authority, const FGrpcChannelParams& Params)
{
	TSharedPtr<IGrpcTransport> Transport = FGrpcTransportRegistry::Get().CreateTransport(Params.BackendName, Params.ConnectionPolicy);
	if (!Transport.IsValid())
	{
		// No matching backend (CreateTransport logged it): every call on this channel completes Unavailable.
		Transport = MakeShared<FGrpcUnavailableTransport>(FString::Printf(TEXT("no gRPC transport backend registered for '%s'"),
			Params.BackendName.IsEmpty() ? TEXT("<default>") : *Params.BackendName));
	}
	return CreateWithTransport(Authority, Transport.ToSharedRef(), Params);
}

TSharedRef<FGrpcChannel> FGrpcChannel::CreateWithTransport(const FString& Authority, TSharedRef<IGrpcTransport> Transport, const FGrpcChannelParams& Params)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	// Private ctor: construct via MakeShareable so TSharedFromThis is wired up.
	return MakeShareable(new FGrpcChannel(Authority, Transport, Params));
}

TSharedRef<IGrpcClientStream> FGrpcChannel::StartCall(const FString& Path, const FGrpcCallOptions& Options)
{
	LLM_SCOPE_BYTAG(GrpcCore);
	FGrpcMetadata RequestHeaders;
	UE::Grpc::BuildRequestHeaders(Authority, Path, Options, RequestHeaders);
	return Transport->StartStream(Authority, Params.Scheme, Path, RequestHeaders, Options.CompletionThread);
}

TFuture<bool> FGrpcChannel::WaitForReady(double TimeoutSeconds)
{
	if (Transport->GetConnectivityState() == EGrpcConnectivityState::Ready)
	{
		TPromise<bool> ReadyPromise;
		TFuture<bool> ReadyFuture = ReadyPromise.GetFuture();
		ReadyPromise.SetValue(true);
		return ReadyFuture;
	}

	// The promise, the shared resolution flag, the timeout ticker handle and the connectivity binding.
	// RESOLUTION: exactly once, by whoever wins bResolved: Ready (true), Shutdown (false, the transport admits no
	// further streams), the timeout (false), ConnectIfIdle rejecting the request (false), or the destruction of the
	// last reference to the state (false). Without a timeout only the connectivity binding holds the state, so
	// destroying the transport (for example by releasing the channel) resolves the wait false on the thread that
	// releases it, instead of destroying an unset promise.
	// CLEANUP: once resolved the connectivity binding is removed from the transport's multicast, but never from
	// inside a broadcast (that would free the executing lambda's captures): the removal is posted to the
	// game-thread execution context. The timeout ticker is a different object, so the resolver removes it directly.
	// THREADING: the timeout runs on the core ticker (game thread). Transports that pump elsewhere (nghttp2
	// TransportThread mode) post their connectivity broadcasts to the game thread, so the resolve and the
	// timeout normally run on one thread; bResolved is atomic so the promise is set exactly once anyway, and
	// the handles are guarded by Mutex because WaitForReady itself may run on another thread.
	struct FWaitState
	{
		~FWaitState()
		{
			TryResolve(false);
		}

		// Returns true when this call resolved the wait.
		bool TryResolve(bool bReady)
		{
			if (bResolved.exchange(true))
			{
				return false;
			}
			Promise.SetValue(bReady);
			return true;
		}

		std::atomic<bool> bResolved{false};
		TPromise<bool> Promise;
		FCriticalSection Mutex;
		FTSTicker::FDelegateHandle TimeoutHandle; // Mutex
		FDelegateHandle StateHandle; // Mutex
	};
	TSharedRef<FWaitState, ESPMode::ThreadSafe> State = MakeShared<FWaitState, ESPMode::ThreadSafe>();
	TFuture<bool> Future = State->Promise.GetFuture();
	TWeakPtr<IGrpcTransport, ESPMode::ThreadSafe> WeakTransport = Transport;

	// Posted, so it never runs inside the broadcast that resolved the wait.
	auto ScheduleUnbind = [WeakTransport, State]()
	{
		GetGameThreadExecutionContext()->Post([WeakTransport, State]()
		{
			FDelegateHandle Handle;
			{
				FScopeLock Lock(&State->Mutex);
				Handle = State->StateHandle;
				State->StateHandle.Reset();
			}
			TSharedPtr<IGrpcTransport, ESPMode::ThreadSafe> PinnedTransport = WeakTransport.Pin();
			if (Handle.IsValid() && PinnedTransport.IsValid())
			{
				PinnedTransport->OnConnectivityStateChanged().Remove(Handle);
			}
		});
	};

	if (TimeoutSeconds > 0.0)
	{
		FTSTicker::FDelegateHandle TimeoutHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[State, ScheduleUnbind](float) -> bool
			{
				if (State->TryResolve(false))
				{
					ScheduleUnbind();
				}
				return false; // one-shot; self-removes
			}), (float)TimeoutSeconds);
		FScopeLock Lock(&State->Mutex);
		State->TimeoutHandle = TimeoutHandle;
	}

	// Resolves with bReady unless already resolved, then cancels the timeout and unbinds.
	auto Resolve = [State, ScheduleUnbind](bool bReady)
	{
		if (!State->TryResolve(bReady))
		{
			return;
		}
		// Cancel the pending timeout (a DIFFERENT object - safe to remove from within this tick).
		FTSTicker::FDelegateHandle TimeoutHandle;
		{
			FScopeLock Lock(&State->Mutex);
			TimeoutHandle = State->TimeoutHandle;
			State->TimeoutHandle.Reset();
		}
		if (TimeoutHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TimeoutHandle);
		}
		ScheduleUnbind();
	};

	FDelegateHandle StateHandle = Transport->OnConnectivityStateChanged().AddLambda(
		[Resolve](EGrpcConnectivityState NewState)
		{
			if (NewState == EGrpcConnectivityState::Ready)
			{
				Resolve(true);
			}
			else if (NewState == EGrpcConnectivityState::Shutdown)
			{
				Resolve(false);
			}
		});
	{
		FScopeLock Lock(&State->Mutex);
		State->StateHandle = StateHandle;
	}
	if (State->bResolved.load())
	{
		// Resolved (on another thread) before the handle was stored: that unbind found no handle.
		ScheduleUnbind();
	}

	// Gate the first RPC on a live connection: an idle transport starts connecting now (D5). A backend that rejects
	// the request (for example a scheme its connection policy forbids) will never become Ready for this channel:
	// resolve false now instead of waiting for the timeout (or forever without one).
	if (!Transport->ConnectIfIdle(Authority, Params.Scheme))
	{
		Resolve(false);
		return Future;
	}

	// A change broadcast between the first check and AddLambda (possible when the transport broadcasts on
	// another thread than this caller's) would otherwise be missed.
	const EGrpcConnectivityState CurrentState = Transport->GetConnectivityState();
	if (CurrentState == EGrpcConnectivityState::Ready)
	{
		Resolve(true);
	}
	else if (CurrentState == EGrpcConnectivityState::Shutdown)
	{
		Resolve(false);
	}

	return Future;
}
}
