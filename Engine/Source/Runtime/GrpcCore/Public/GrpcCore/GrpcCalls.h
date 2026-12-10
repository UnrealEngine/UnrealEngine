// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcCallOptions.h"
#include "GrpcCore/GrpcChannel.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcFraming.h"
#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCore/GrpcResult.h"
#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/IGrpcTransport.h"
#include "Async/Future.h"
#include "Delegates/Delegate.h"
#include "HAL/PlatformTime.h"
#include "Templates/SharedPointer.h"

#include <atomic>

// Forward-declared at GLOBAL scope so references below bind to ::FProtoMessage (defined in
// ProtoCore/ProtoMessage.h). Without this, an elaborated `class FProtoMessage` inside the
// UE::Grpc::Private namespace would declare a phantom namespace-local type.
class FProtoMessage;

// Typed RPC call objects layered on IGrpcClientStream + ProtoCore. The call layer owns gRPC framing:
// it EncodeFrame's outbound payloads (serialized via TReq.SerializeToArray) and feeds inbound raw
// DATA bytes through an FGrpcFrameReader, parsing each whole frame into a TResp via ParseFromArray.
// Req/Resp are FProtoMessage subclasses.
//
// Serialization contract (FROZEN):
//   send: TReq.SerializeToArray(Bytes) -> UE::Grpc::EncodeFrame -> stream->SendMessage
//         (same bytes, built in one buffer by SerializeAndFrame and handed over via SendMessage(TArray&&))
//   recv: per frame -> TResp Resp; Resp.ParseFromArray(payload); on parse failure produce
//         FGrpcError(Internal, "failed to parse response").
//
// THREADING: every piece of call state (stream ref, delegate bindings, deadline timer, frame reader,
// promise, flags) is confined to the call's completion context,
// Transport->GetCompletionContext(Options.CompletionThread). When the caller already runs on that context
// (the default: game thread calling with game-thread completion) the call starts inline, as before.
// Otherwise the request is serialized on the caller thread (the request is only borrowed) and the stream
// start, delegate binding, deadline and first send are posted to the context; later Write / WritesDone /
// Cancel calls from other threads, or from the context before that posted start ran, are posted behind it
// (FIFO). On the context an operation runs inline only once the start ran AND no operation posted earlier
// from the context is still queued, so a later inline operation never overtakes a queued one. Posted
// operations hold the call strongly, so releasing the call right after calling them does not skip them.
// Cancel keeps the call alive until the stream's close arrives, so its promise is set exactly once.
// Releasing an active stream call without Cancel cancels its stream and completes it as Cancelled.
// Only bActive and bWritesDoneRequested are read across threads (atomic). A posted start that is
// destroyed without running (context gone, static teardown) completes the call with Unavailable instead
// of breaking its promise. After the completion context shut down (module shutdown: GrpcCore for the
// game-thread context, the backend for a transport-thread context), dropped work and the completions it
// carries (the Unavailable / Cancelled results above, promise continuations) run on the posting thread, not
// on the completion context. This is by design: there is no context left to marshal them to.
// DEADLINE: Options.Deadline counts from the RPC invocation (Invoke / MakeServerStreamCall / MakeBidiStreamCall).
// A start posted to the completion context sends the time left when it runs as grpc-timeout and arms the local
// timer with it; when none is left the call completes DeadlineExceeded at once without opening a stream.
// MESSAGE HANDLERS: a stream call started off its completion context can deliver messages before the factory
// returns. Pass the handler to MakeServerStreamCall / MakeBidiStreamCall (bound before the start) instead of
// binding OnMessage() afterwards. Binding afterwards is safe only on the completion context (the default: game
// thread with game-thread completion), where the start runs inline and nothing is delivered before the next
// drain. Generated stubs return the call already started, so the same rule applies to them.
//
// RECEIVE: a frame with the compressed flag set fails the call (Internal) and cancels its stream: no codec
// exists and no grpc-accept-encoding is sent. A stream that closes OK with a partial message still buffered
// completes with Internal ("stream ended with an incomplete message").

namespace UE::Grpc::Private
{
	// Shared, non-template helpers (implemented in GrpcCalls.cpp) so the templates stay thin.

	// Serializes Message straight into OutFramed after the 5-byte gRPC frame header (one allocation).
	// Returns false on serialization failure. bCompress is reserved (no codec): the compressed flag is
	// always written as 0.
	GRPCCORE_API bool SerializeAndFrame(const FProtoMessage& Message, bool bCompress, TArray<uint8>& OutFramed);

	// The well-known parse-failure error.
	GRPCCORE_API FGrpcError MakeParseError();

	// The error for a frame reader that stopped decoding: ResourceExhausted for a message over the maximum
	// receive size, Internal for a malformed frame. A call that sees it completes at once and cancels its
	// stream (RST_STREAM).
	GRPCCORE_API FGrpcError MakeFrameReaderError(const FGrpcFrameReader& Reader);

	// The error for a received frame with the compressed flag set (no codec; like a frame reader error, the call
	// completes at once and cancels its stream).
	GRPCCORE_API FGrpcError MakeCompressedMessageError();

	// The error for a stream that closed OK while a partial message was still buffered.
	GRPCCORE_API FGrpcError MakeIncompleteMessageError();

	// The error for a call whose deadline passed.
	GRPCCORE_API FGrpcError MakeDeadlineExceededError();

	// For a start posted to the completion context: shortens Options.Deadline by the time elapsed since
	// InvokedAtSeconds (FPlatformTime::Seconds() when the RPC was invoked), so the grpc-timeout header and the local
	// timer both count from the invocation. Returns false when no time is left (the call then fails with
	// DeadlineExceeded without opening a stream). Returns true and changes nothing without a deadline.
	GRPCCORE_API bool ApplyElapsedToDeadline(FGrpcCallOptions& Options, double InvokedAtSeconds);

	// A task for IGrpcExecutionContext::Post: runs Run when executed, or Dropped when it is destroyed
	// without running (the context rejected it, or it was still queued at shutdown / static teardown).
	template <typename TRun, typename TDropped>
	class TGrpcContextTask
	{
	public:
		TGrpcContextTask(TRun&& InRun, TDropped&& InDropped)
			: Run(MoveTemp(InRun))
			, Dropped(MoveTemp(InDropped))
		{
		}

		TGrpcContextTask(TGrpcContextTask&& Other)
			: Run(MoveTemp(Other.Run))
			, Dropped(MoveTemp(Other.Dropped))
			, bDone(Other.bDone)
		{
			Other.bDone = true;
		}

		TGrpcContextTask(const TGrpcContextTask&) = delete;
		TGrpcContextTask& operator=(const TGrpcContextTask&) = delete;
		TGrpcContextTask& operator=(TGrpcContextTask&&) = delete;

		~TGrpcContextTask()
		{
			if (!bDone)
			{
				bDone = true;
				Dropped();
			}
		}

		void operator()()
		{
			bDone = true;
			Run();
		}

	private:
		TRun Run;
		TDropped Dropped;
		bool bDone = false;
	};

	template <typename TRun, typename TDropped>
	TGrpcContextTask<TRun, TDropped> MakeContextTask(TRun Run, TDropped Dropped)
	{
		return TGrpcContextTask<TRun, TDropped>(MoveTemp(Run), MoveTemp(Dropped));
	}

	// For the stream call destructors: an active call released without Cancel() cancels its stream and
	// completes as Cancelled. On the completion context (or with no context) that happens inline; elsewhere
	// it is posted to the context, and if the context drops the task the promise is still fulfilled.
	// Nothing calls back into the dead call: its stream delegates hold it weakly.
	inline void CancelReleasedCall(TSharedPtr<IGrpcExecutionContext> Context, TSharedPtr<IGrpcClientStream> Stream, TPromise<FGrpcError>&& Promise)
	{
		if (!Context.IsValid() || Context->IsCurrent())
		{
			if (Stream.IsValid())
			{
				Stream->Cancel();
			}
			Promise.SetValue(FGrpcError(EGrpcStatus::Cancelled, TEXT("call released while active")));
			return;
		}
		TSharedRef<TPromise<FGrpcError>> Shared = MakeShared<TPromise<FGrpcError>>(MoveTemp(Promise));
		Context->Post(MakeContextTask(
			[Stream, Shared]()
			{
				if (Stream.IsValid())
				{
					Stream->Cancel();
				}
				Shared->SetValue(FGrpcError(EGrpcStatus::Cancelled, TEXT("call released while active")));
			},
			[Shared]()
			{
				Shared->SetValue(FGrpcError(EGrpcStatus::Cancelled, TEXT("call released while active")));
			}));
	}
}

namespace UE::Grpc
{
// === Unary ===
// Fire-and-forget helper that returns a TFuture resolved with the single response or an error.
template <typename TReq, typename TResp>
class FGrpcUnaryCall
{
public:
	static TFuture<FGrpcResult<TResp>> Invoke(TSharedRef<FGrpcChannel> Channel, const FString& Path, const TReq& Request, const FGrpcCallOptions& Options)
	{
		const double InvokedAt = FPlatformTime::Seconds(); // the deadline counts from here (see DEADLINE above)
		TSharedRef<FState> State = MakeShared<FState>();
		TFuture<FGrpcResult<TResp>> Future = State->Promise.GetFuture();
		TSharedRef<IGrpcExecutionContext> Context = Channel->GetTransport()->GetCompletionContext(Options.CompletionThread);

		// Serialize on the caller (Request is only borrowed), straight into the framed buffer.
		TArray<uint8> Framed;
		const bool bSerialized = UE::Grpc::Private::SerializeAndFrame(Request, Options.bCompress, Framed);

		if (Context->IsCurrent())
		{
			StartOnContext(State, Channel, Path, Options, Context, MoveTemp(Framed), bSerialized);
		}
		else
		{
			Context->Post(UE::Grpc::Private::MakeContextTask(
				[State, Channel, Path, StartOptions = Options, Context, Framed = MoveTemp(Framed), bSerialized, InvokedAt]() mutable
				{
					if (!UE::Grpc::Private::ApplyElapsedToDeadline(StartOptions, InvokedAt))
					{
						// Expired while queued: nothing else has touched State.
						State->bResolved = true;
						State->Promise.SetValue(FGrpcResult<TResp>::MakeError(UE::Grpc::Private::MakeDeadlineExceededError()));
						return;
					}
					StartOnContext(State, Channel, Path, StartOptions, Context, MoveTemp(Framed), bSerialized);
				},
				[State]()
				{
					// The start never ran, so nothing else can touch State.
					if (!State->bResolved)
					{
						State->bResolved = true;
						State->Promise.SetValue(FGrpcResult<TResp>::MakeError(
							FGrpcError(EGrpcStatus::Unavailable, TEXT("completion context unavailable"))));
					}
				}));
		}

		return Future;
	}

private:
	// State shared between the stream delegates, touched only on the completion context. It owns the
	// stream ref so the stream stays alive for the call's lifetime; the lambdas capture only State (not the
	// stream), and the close handler releases State->Stream to break the State<->Stream cycle once the
	// call is done.
	struct FState
	{
		TPromise<FGrpcResult<TResp>> Promise;
		FGrpcFrameReader Reader;
		TOptional<TResp> Response;
		TSharedPtr<IGrpcClientStream> Stream;
		TSharedPtr<IGrpcExecutionContext> Context;
		FGrpcTimerHandle DeadlineTimer;
		bool bResolved = false;
		bool bParseError = false;
	};

	// Runs on the completion context.
	static void StartOnContext(const TSharedRef<FState>& State, const TSharedRef<FGrpcChannel>& Channel, const FString& Path,
		const FGrpcCallOptions& Options, const TSharedRef<IGrpcExecutionContext>& Context, TArray<uint8>&& Framed, bool bSerialized)
	{
		TSharedRef<IGrpcClientStream> Stream = Channel->StartCall(Path, Options);
		State->Stream = Stream;
		State->Context = Context;
		State->Reader.Reset();

		Stream->OnMessageBytes().BindLambda([State](TArrayView<const uint8> RawChunk)
		{
			if (State->bResolved)
			{
				return;
			}
			State->Reader.Append(RawChunk);
			FGrpcFrame Frame;
			bool bCompressedFrame = false;
			while (State->Reader.NextFrame(Frame))
			{
				if (Frame.bCompressed)
				{
					bCompressedFrame = true;
					break;
				}
				TResp Resp;
				if (Resp.ParseFromArray(Frame.Payload))
				{
					// Unary: keep the first message; ignore any extras (shouldn't happen).
					if (!State->Response.IsSet())
					{
						State->Response.Emplace(MoveTemp(Resp));
					}
				}
				else
				{
					State->bParseError = true;
				}
			}
			if (State->Reader.HasError() || bCompressedFrame)
			{
				// Oversized (ResourceExhausted), malformed or compressed (Internal) frame: resolve now and reset the
				// stream instead of waiting for the server. The close that follows only breaks the State<->Stream cycle.
				State->bResolved = true;
				if (State->Context.IsValid())
				{
					State->Context->CancelTimer(State->DeadlineTimer);
				}
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(bCompressedFrame
					? UE::Grpc::Private::MakeCompressedMessageError()
					: UE::Grpc::Private::MakeFrameReaderError(State->Reader)));
				// Local ref: a close delivered synchronously inside Cancel() resets State->Stream.
				if (TSharedPtr<IGrpcClientStream> StreamRef = State->Stream)
				{
					StreamRef->Cancel();
				}
			}
		});

		Stream->OnClosed().BindLambda([State](EGrpcStatus Status, const FGrpcMetadata& Trailers)
		{
			if (State->bResolved)
			{
				// Already resolved (frame error, deadline or local failure): only break the State<->Stream cycle.
				State->Stream.Reset();
				State->Context.Reset();
				return;
			}
			State->bResolved = true;
			if (State->Context.IsValid())
			{
				State->Context->CancelTimer(State->DeadlineTimer);
			}

			FGrpcError TrailerError = UE::Grpc::ParseTrailers(Trailers);
			// Prefer the explicit stream-close status when trailers lacked a usable status.
			if (Trailers.Find(UE::Grpc::Header_GrpcStatus) == nullptr)
			{
				TrailerError.Status = Status;
			}

			if (State->Reader.HasError())
			{
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(UE::Grpc::Private::MakeFrameReaderError(State->Reader)));
			}
			else if (State->bParseError)
			{
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(UE::Grpc::Private::MakeParseError()));
			}
			else if (TrailerError.Status == EGrpcStatus::Ok && State->Reader.NumBufferedBytes() > 0)
			{
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(UE::Grpc::Private::MakeIncompleteMessageError()));
			}
			else if (TrailerError.Status == EGrpcStatus::Ok)
			{
				if (State->Response.IsSet())
				{
					State->Promise.SetValue(FGrpcResult<TResp>::MakeOk(MoveTemp(State->Response.GetValue())));
				}
				else
				{
					// OK status but no message: protocol violation for unary.
					State->Promise.SetValue(FGrpcResult<TResp>::MakeError(
						FGrpcError(EGrpcStatus::Internal, TEXT("missing response message"))));
				}
			}
			else
			{
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(MoveTemp(TrailerError)));
			}

			// Break the State<->Stream cycle now that the call is complete.
			State->Stream.Reset();
			State->Context.Reset();
		});

		// The wire header is built by StartCall; enforce the same relative deadline locally, even
		// while this stream is waiting for capacity or a response. The timer runs on the completion context
		// (by the wall clock; a posted start already shortened Options.Deadline by its queueing time).
		if (Options.Deadline.IsSet())
		{
			const double DeadlineSeconds = FMath::Max(0.0, Options.Deadline.GetValue().GetTotalSeconds());
			State->DeadlineTimer = Context->AddTimer(DeadlineSeconds, [State]()
			{
				if (State->bResolved)
				{
					return;
				}
				State->bResolved = true;
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(UE::Grpc::Private::MakeDeadlineExceededError()));
				if (State->Stream.IsValid())
				{
					State->Stream->Cancel();
					State->Stream.Reset();
				}
				State->Context.Reset();
			});
		}

		// Send the single request, then half-close.
		if (bSerialized)
		{
			Stream->SendMessage(MoveTemp(Framed));
			Stream->SendWritesDone();
		}
		else
		{
			// Local serialization failure: resolve immediately and cancel the stream.
			if (!State->bResolved)
			{
				State->bResolved = true;
				State->Promise.SetValue(FGrpcResult<TResp>::MakeError(
					FGrpcError(EGrpcStatus::Internal, TEXT("failed to serialize request"))));
			}
			Stream->Cancel();
			// OnClosed returns early once resolved, so break the State<->Stream cycle (and drop the deadline
			// timer) here.
			Context->CancelTimer(State->DeadlineTimer);
			State->Stream.Reset();
			State->Context.Reset();
		}
	}
};

// === Server-streaming ===
// One request, a stream of responses delivered via OnMessage(), completion via OnComplete().
template <typename TReq, typename TResp>
class FGrpcServerStreamCall : public TSharedFromThis<FGrpcServerStreamCall<TReq, TResp>>
{
public:
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnMessage, const TResp&);

	FOnMessage& OnMessage() { return OnMessageDelegate; }

	TFuture<FGrpcError> OnComplete() { return CompletePromise.GetFuture(); }

	// Releasing the last reference while the call is active (no Cancel(), no close yet) cancels the stream
	// and completes the call as Cancelled. Every posted operation and the cancel keep-alive hold the call, so
	// nothing else can touch its state here.
	~FGrpcServerStreamCall()
	{
		if (bCompleted)
		{
			return;
		}
		bCompleted = true;
		bActive = false;
		// CancelTimer must run on the context. Elsewhere the timer is left to fire: it holds the call weakly.
		if (Context.IsValid() && DeadlineTimer.IsValid() && Context->IsCurrent())
		{
			Context->CancelTimer(DeadlineTimer);
		}
		UE::Grpc::Private::CancelReleasedCall(Context, MoveTemp(Stream), MoveTemp(CompletePromise));
	}

	// Any thread: runs on the completion context (posted when called from elsewhere). The call stays alive
	// until the stream's close arrives, even if the caller releases it right away.
	void Cancel()
	{
		RunOnContext([](FGrpcServerStreamCall& Self)
		{
			if (Self.Stream.IsValid() && !Self.bCompleted)
			{
				// Released in Complete. Set first: the stream may close synchronously.
				Self.CancelKeepAlive = Self.AsShared();
				Self.Stream->Cancel();
			}
		});
	}

	bool IsActive() const { return bActive.load(); }

	// Internal: wires up the stream and sends the single request. Called by MakeServerStreamCall.
	void Start(TSharedRef<FGrpcChannel> Channel, const FString& Path, const TReq& Request, const FGrpcCallOptions& Options)
	{
		// Set before the call object is shared; read-only afterwards.
		const double InvokedAt = FPlatformTime::Seconds(); // the deadline counts from here (see DEADLINE above)
		Context = Channel->GetTransport()->GetCompletionContext(Options.CompletionThread);
		bActive = true;

		TArray<uint8> Framed;
		const bool bSerialized = UE::Grpc::Private::SerializeAndFrame(Request, Options.bCompress, Framed);
		if (Context->IsCurrent())
		{
			StartOnContext(Channel, Path, Options, MoveTemp(Framed), bSerialized);
			return;
		}
		TSharedRef<FGrpcServerStreamCall> Self = this->AsShared();
		Context->Post(UE::Grpc::Private::MakeContextTask(
			[Self, Channel, Path, StartOptions = Options, Framed = MoveTemp(Framed), bSerialized, InvokedAt]() mutable
			{
				if (!UE::Grpc::Private::ApplyElapsedToDeadline(StartOptions, InvokedAt))
				{
					Self->bStarted = true; // no stream: later operations run inline and find none
					Self->Complete(UE::Grpc::Private::MakeDeadlineExceededError());
					return;
				}
				Self->StartOnContext(Channel, Path, StartOptions, MoveTemp(Framed), bSerialized);
			},
			[Self]()
			{
				Self->Complete(FGrpcError(EGrpcStatus::Unavailable, TEXT("completion context unavailable")));
			}));
	}

private:
	// Runs on the completion context.
	void StartOnContext(const TSharedRef<FGrpcChannel>& Channel, const FString& Path, const FGrpcCallOptions& Options, TArray<uint8>&& Framed, bool bSerialized)
	{
		// Weak self-capture: the caller owns the returned call object. Stream is a member, so a strong
		// self-capture would form a Call<->Stream cycle. With a weak capture the call (and its stream)
		// are released as soon as the caller drops its handle.
		bStarted = true;
		TWeakPtr<FGrpcServerStreamCall> WeakSelf = this->AsShared();
		Stream = Channel->StartCall(Path, Options);
		Reader.Reset();

		Stream->OnMessageBytes().BindLambda([WeakSelf](TArrayView<const uint8> RawChunk)
		{
			if (TSharedPtr<FGrpcServerStreamCall> Self = WeakSelf.Pin())
			{
				Self->HandleBytes(RawChunk);
			}
		});

		Stream->OnClosed().BindLambda([WeakSelf](EGrpcStatus Status, const FGrpcMetadata& Trailers)
		{
			if (TSharedPtr<FGrpcServerStreamCall> Self = WeakSelf.Pin())
			{
				Self->HandleClosed(Status, Trailers);
			}
		});

		if (Options.Deadline.IsSet())
		{
			const double DeadlineSeconds = FMath::Max(0.0, Options.Deadline.GetValue().GetTotalSeconds());
			DeadlineTimer = Context->AddTimer(DeadlineSeconds, [WeakSelf]()
			{
				TSharedPtr<FGrpcServerStreamCall> Self = WeakSelf.Pin();
				if (!Self.IsValid() || Self->bCompleted)
				{
					return;
				}
				Self->Complete(UE::Grpc::Private::MakeDeadlineExceededError());
				Self->Stream->Cancel();
			});
		}

		if (bSerialized)
		{
			Stream->SendMessage(MoveTemp(Framed));
			Stream->SendWritesDone();
		}
		else
		{
			Complete(FGrpcError(EGrpcStatus::Internal, TEXT("failed to serialize request")));
			Stream->Cancel();
		}
	}

	// Runs Fn(*this) on the completion context: inline when already there and the start has run, else
	// posted. The posted task holds the call strongly (one-shot, so no cycle): releasing the call right
	// after Cancel() does not skip it. On the context before a posted start ran, the post lands behind that
	// start (FIFO), so the operation is not lost. No pending-post counter (unlike the bidi call): Cancel is
	// the only operation and it is idempotent, so an inline Cancel overtaking a queued one changes nothing.
	template <typename TFn>
	void RunOnContext(TFn Fn)
	{
		if (!Context.IsValid() || (Context->IsCurrent() && bStarted))
		{
			Fn(*this);
			return;
		}
		TSharedRef<FGrpcServerStreamCall> Self = this->AsShared();
		Context->Post([Self, Fn = MoveTemp(Fn)]() mutable
		{
			Fn(*Self);
		});
	}

	void HandleBytes(TArrayView<const uint8> RawChunk)
	{
		if (!bActive)
		{
			return;
		}
		Reader.Append(RawChunk);
		FGrpcFrame Frame;
		bool bCompressedFrame = false;
		while (Reader.NextFrame(Frame))
		{
			if (Frame.bCompressed)
			{
				bCompressedFrame = true;
				break;
			}
			TResp Resp;
			if (Resp.ParseFromArray(Frame.Payload))
			{
				OnMessageDelegate.Broadcast(Resp);
			}
			else
			{
				bParseError = true;
			}
		}
		if ((Reader.HasError() || bCompressedFrame) && !bCompleted)
		{
			// Oversized (ResourceExhausted), malformed or compressed (Internal) frame: complete now and reset the
			// stream instead of waiting for the server. The close that follows finds the call completed.
			Complete(bCompressedFrame ? UE::Grpc::Private::MakeCompressedMessageError() : UE::Grpc::Private::MakeFrameReaderError(Reader));
			if (Stream.IsValid())
			{
				Stream->Cancel();
			}
		}
	}

	void HandleClosed(EGrpcStatus Status, const FGrpcMetadata& Trailers)
	{
		FGrpcError TrailerError = UE::Grpc::ParseTrailers(Trailers);
		if (Trailers.Find(UE::Grpc::Header_GrpcStatus) == nullptr)
		{
			TrailerError.Status = Status;
		}

		if (Reader.HasError())
		{
			Complete(UE::Grpc::Private::MakeFrameReaderError(Reader));
		}
		else if (bParseError)
		{
			Complete(UE::Grpc::Private::MakeParseError());
		}
		else if (TrailerError.Status == EGrpcStatus::Ok && Reader.NumBufferedBytes() > 0)
		{
			Complete(UE::Grpc::Private::MakeIncompleteMessageError());
		}
		else
		{
			Complete(MoveTemp(TrailerError));
		}
	}

	void Complete(FGrpcError Error)
	{
		if (bCompleted)
		{
			return;
		}
		// Callers hold a strong reference; the local still defers a possible last release to the return.
		auto KeepAliveUntilReturn = MoveTemp(CancelKeepAlive);
		bCompleted = true;
		bActive = false;
		if (Context.IsValid() && DeadlineTimer.IsValid())
		{
			Context->CancelTimer(DeadlineTimer);
		}
		CompletePromise.SetValue(MoveTemp(Error));
	}

	TSharedPtr<IGrpcClientStream> Stream;
	TSharedPtr<IGrpcExecutionContext> Context;
	FGrpcTimerHandle DeadlineTimer;
	FOnMessage OnMessageDelegate;
	TPromise<FGrpcError> CompletePromise;
	FGrpcFrameReader Reader;
	std::atomic<bool> bActive{false}; // written on the context (and by Start), read from any thread
	TSharedPtr<FGrpcServerStreamCall> CancelKeepAlive; // completion context only: set by Cancel, reset in Complete
	bool bStarted = false; // completion context only: StartOnContext ran
	bool bCompleted = false;
	bool bParseError = false;
};

// === Bidirectional / client-streaming ===
// Client writes a stream of requests (Write/WritesDone), server replies with a stream of responses.
template <typename TReq, typename TResp>
class FGrpcBidiStreamCall : public TSharedFromThis<FGrpcBidiStreamCall<TReq, TResp>>
{
public:
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnMessage, const TResp&);

	FOnMessage& OnMessage() { return OnMessageDelegate; }

	TFuture<FGrpcError> OnComplete() { return CompletePromise.GetFuture(); }

	// Releasing the last reference while the call is active cancels the stream and completes the call as
	// Cancelled (see ~FGrpcServerStreamCall).
	~FGrpcBidiStreamCall()
	{
		if (bCompleted)
		{
			return;
		}
		bCompleted = true;
		bActive = false;
		// CancelTimer must run on the context. Elsewhere the timer is left to fire: it holds the call weakly.
		if (Context.IsValid() && DeadlineTimer.IsValid() && Context->IsCurrent())
		{
			Context->CancelTimer(DeadlineTimer);
		}
		UE::Grpc::Private::CancelReleasedCall(Context, MoveTemp(Stream), MoveTemp(CompletePromise));
	}

	// Serializes, frames, and sends a request. Returns false if the stream is closed, WritesDone() or
	// Cancel() was already called, or serialization fails. Any thread: from outside the completion context
	// (or on it while the start or an earlier operation is still queued) the send is posted behind them
	// (FIFO), and true means "queued" (a stream that closes meanwhile drops it). A queued send is also
	// dropped when WritesDone() or Cancel() ran on the context first: that only happens when Write and
	// WritesDone / Cancel race on two threads, and Write already returned true.
	bool Write(const TReq& Request)
	{
		if (!bActive || bWritesDoneRequested.load())
		{
			return false;
		}
		TArray<uint8> Framed;
		if (!UE::Grpc::Private::SerializeAndFrame(Request, bCompress, Framed))
		{
			return false;
		}
		if (!CanRunInline())
		{
			RunOnContext([Framed = MoveTemp(Framed)](FGrpcBidiStreamCall& Self) mutable
			{
				if (Self.bActive && !Self.bHalfCloseSent && Self.Stream.IsValid())
				{
					Self.Stream->SendMessage(MoveTemp(Framed));
				}
			});
			return true;
		}
		return Stream.IsValid() && Stream->SendMessage(MoveTemp(Framed));
	}

	// Client half-close: no more writes (later Write calls return false). Any thread (posted to the
	// completion context).
	void WritesDone()
	{
		bWritesDoneRequested = true;
		RunOnContext([](FGrpcBidiStreamCall& Self)
		{
			Self.bHalfCloseSent = true;
			if (Self.Stream.IsValid())
			{
				Self.Stream->SendWritesDone();
			}
		});
	}

	// Any thread (posted to the completion context). Later Write calls return false. The call stays alive
	// until the stream's close arrives, even if the caller releases it right away.
	void Cancel()
	{
		bWritesDoneRequested = true;
		RunOnContext([](FGrpcBidiStreamCall& Self)
		{
			Self.bHalfCloseSent = true;
			if (Self.Stream.IsValid() && !Self.bCompleted)
			{
				// Released in Complete. Set first: the stream may close synchronously.
				Self.CancelKeepAlive = Self.AsShared();
				Self.Stream->Cancel();
			}
		});
	}

	bool IsActive() const { return bActive.load(); }

	// Internal: wires up the stream (no request sent - caller drives writes). Called by
	// MakeBidiStreamCall.
	void Start(TSharedRef<FGrpcChannel> Channel, const FString& Path, const FGrpcCallOptions& Options)
	{
		// Set before the call object is shared; read-only afterwards.
		const double InvokedAt = FPlatformTime::Seconds(); // the deadline counts from here (see DEADLINE above)
		bCompress = Options.bCompress;
		Context = Channel->GetTransport()->GetCompletionContext(Options.CompletionThread);
		bActive = true;

		if (Context->IsCurrent())
		{
			StartOnContext(Channel, Path, Options);
			return;
		}
		TSharedRef<FGrpcBidiStreamCall> Self = this->AsShared();
		Context->Post(UE::Grpc::Private::MakeContextTask(
			[Self, Channel, Path, StartOptions = Options, InvokedAt]() mutable
			{
				if (!UE::Grpc::Private::ApplyElapsedToDeadline(StartOptions, InvokedAt))
				{
					Self->bStarted = true; // no stream: later operations run inline and find none
					Self->Complete(UE::Grpc::Private::MakeDeadlineExceededError());
					return;
				}
				Self->StartOnContext(Channel, Path, StartOptions);
			},
			[Self]()
			{
				Self->Complete(FGrpcError(EGrpcStatus::Unavailable, TEXT("completion context unavailable")));
			}));
	}

private:
	// Runs on the completion context.
	void StartOnContext(const TSharedRef<FGrpcChannel>& Channel, const FString& Path, const FGrpcCallOptions& Options)
	{
		// Weak self-capture (see FGrpcServerStreamCall::StartOnContext) to avoid a Call<->Stream cycle.
		bStarted = true;
		TWeakPtr<FGrpcBidiStreamCall> WeakSelf = this->AsShared();
		Stream = Channel->StartCall(Path, Options);
		Reader.Reset();

		Stream->OnMessageBytes().BindLambda([WeakSelf](TArrayView<const uint8> RawChunk)
		{
			if (TSharedPtr<FGrpcBidiStreamCall> Self = WeakSelf.Pin())
			{
				Self->HandleBytes(RawChunk);
			}
		});

		Stream->OnClosed().BindLambda([WeakSelf](EGrpcStatus Status, const FGrpcMetadata& Trailers)
		{
			if (TSharedPtr<FGrpcBidiStreamCall> Self = WeakSelf.Pin())
			{
				Self->HandleClosed(Status, Trailers);
			}
		});

		if (Options.Deadline.IsSet())
		{
			const double DeadlineSeconds = FMath::Max(0.0, Options.Deadline.GetValue().GetTotalSeconds());
			DeadlineTimer = Context->AddTimer(DeadlineSeconds, [WeakSelf]()
			{
				TSharedPtr<FGrpcBidiStreamCall> Self = WeakSelf.Pin();
				if (!Self.IsValid() || Self->bCompleted)
				{
					return;
				}
				Self->Complete(UE::Grpc::Private::MakeDeadlineExceededError());
				Self->Stream->Cancel();
			});
		}
	}

	// True when an operation may run inline: on the completion context, the start has run and no posted
	// operation is still queued (running inline then would overtake it). Reads bStarted only after
	// IsCurrent() confirmed the context.
	bool CanRunInline() const
	{
		return !Context.IsValid() || (Context->IsCurrent() && bStarted && PendingPosts.load() == 0);
	}

	// Runs Fn(*this) on the completion context: inline when CanRunInline(), else posted behind the start and
	// every earlier posted operation (FIFO). The posted task holds the call strongly (one-shot, so no
	// cycle): releasing the call right after Write / WritesDone / Cancel does not skip them.
	// PendingPosts counts every post, from any thread: it is incremented before the post and decremented in
	// the posted task before Fn runs. So an operation queued on a worker that then hands off to the context
	// thread outside the context queue (AsyncTask, an event, a future) is not overtaken by a later inline
	// operation. A task the context drops unrun leaves the count raised; later operations then post too
	// (the context is gone, so they are dropped as well).
	template <typename TFn>
	void RunOnContext(TFn Fn)
	{
		if (CanRunInline())
		{
			Fn(*this);
			return;
		}
		PendingPosts.fetch_add(1);
		TSharedRef<FGrpcBidiStreamCall> Self = this->AsShared();
		Context->Post([Self, Fn = MoveTemp(Fn)]() mutable
		{
			Self->PendingPosts.fetch_sub(1);
			Fn(*Self);
		});
	}

	void HandleBytes(TArrayView<const uint8> RawChunk)
	{
		if (!bActive)
		{
			return;
		}
		Reader.Append(RawChunk);
		FGrpcFrame Frame;
		bool bCompressedFrame = false;
		while (Reader.NextFrame(Frame))
		{
			if (Frame.bCompressed)
			{
				bCompressedFrame = true;
				break;
			}
			TResp Resp;
			if (Resp.ParseFromArray(Frame.Payload))
			{
				OnMessageDelegate.Broadcast(Resp);
			}
			else
			{
				bParseError = true;
			}
		}
		if ((Reader.HasError() || bCompressedFrame) && !bCompleted)
		{
			// Oversized (ResourceExhausted), malformed or compressed (Internal) frame: complete now and reset the
			// stream instead of waiting for the server. The close that follows finds the call completed.
			Complete(bCompressedFrame ? UE::Grpc::Private::MakeCompressedMessageError() : UE::Grpc::Private::MakeFrameReaderError(Reader));
			if (Stream.IsValid())
			{
				Stream->Cancel();
			}
		}
	}

	void HandleClosed(EGrpcStatus Status, const FGrpcMetadata& Trailers)
	{
		FGrpcError TrailerError = UE::Grpc::ParseTrailers(Trailers);
		if (Trailers.Find(UE::Grpc::Header_GrpcStatus) == nullptr)
		{
			TrailerError.Status = Status;
		}

		if (Reader.HasError())
		{
			Complete(UE::Grpc::Private::MakeFrameReaderError(Reader));
		}
		else if (bParseError)
		{
			Complete(UE::Grpc::Private::MakeParseError());
		}
		else if (TrailerError.Status == EGrpcStatus::Ok && Reader.NumBufferedBytes() > 0)
		{
			Complete(UE::Grpc::Private::MakeIncompleteMessageError());
		}
		else
		{
			Complete(MoveTemp(TrailerError));
		}
	}

	void Complete(FGrpcError Error)
	{
		if (bCompleted)
		{
			return;
		}
		// Callers hold a strong reference; the local still defers a possible last release to the return.
		auto KeepAliveUntilReturn = MoveTemp(CancelKeepAlive);
		bCompleted = true;
		bActive = false;
		if (Context.IsValid() && DeadlineTimer.IsValid())
		{
			Context->CancelTimer(DeadlineTimer);
		}
		CompletePromise.SetValue(MoveTemp(Error));
	}

	TSharedPtr<IGrpcClientStream> Stream;
	TSharedPtr<IGrpcExecutionContext> Context;
	FGrpcTimerHandle DeadlineTimer;
	FOnMessage OnMessageDelegate;
	TPromise<FGrpcError> CompletePromise;
	FGrpcFrameReader Reader;
	std::atomic<bool> bActive{false}; // written on the context (and by Start), read from any thread
	std::atomic<bool> bWritesDoneRequested{false}; // set by WritesDone / Cancel on any thread; Write fails after
	TSharedPtr<FGrpcBidiStreamCall> CancelKeepAlive; // completion context only: set by Cancel, reset in Complete
	std::atomic<int32> PendingPosts{0}; // operations posted (from any thread) and not yet run
	bool bHalfCloseSent = false; // completion context only: WritesDone or Cancel ran; queued sends are dropped
	bool bStarted = false; // completion context only: StartOnContext ran
	bool bCompleted = false;
	bool bParseError = false;
	bool bCompress = false;
};
}

// === FROZEN factory free functions the generated stubs call ===
namespace UE::Grpc
{
	template <typename TReq, typename TResp>
	TFuture<FGrpcResult<TResp>> MakeUnaryCall(TSharedRef<FGrpcChannel> Channel, const FString& Path, const TReq& Request, const FGrpcCallOptions& Options)
	{
		return FGrpcUnaryCall<TReq, TResp>::Invoke(Channel, Path, Request, Options);
	}

	// OnMessage, when set, is bound to the call's OnMessage() before the call starts, so it sees every message even
	// when the call starts off its completion context (see MESSAGE HANDLERS at the top of this file). It runs on the
	// completion context.
	template <typename TReq, typename TResp>
	TSharedPtr<FGrpcServerStreamCall<TReq, TResp>> MakeServerStreamCall(TSharedRef<FGrpcChannel> Channel, const FString& Path, const TReq& Request, const FGrpcCallOptions& Options,
		TFunction<void(const TResp&)> OnMessage = TFunction<void(const TResp&)>())
	{
		TSharedRef<FGrpcServerStreamCall<TReq, TResp>> Call = MakeShared<FGrpcServerStreamCall<TReq, TResp>>();
		if (OnMessage)
		{
			Call->OnMessage().AddLambda([OnMessage = MoveTemp(OnMessage)](const TResp& Message) { OnMessage(Message); });
		}
		Call->Start(Channel, Path, Request, Options);
		return Call;
	}

	// OnMessage: as for MakeServerStreamCall.
	template <typename TReq, typename TResp>
	TSharedPtr<FGrpcBidiStreamCall<TReq, TResp>> MakeBidiStreamCall(TSharedRef<FGrpcChannel> Channel, const FString& Path, const FGrpcCallOptions& Options,
		TFunction<void(const TResp&)> OnMessage = TFunction<void(const TResp&)>())
	{
		TSharedRef<FGrpcBidiStreamCall<TReq, TResp>> Call = MakeShared<FGrpcBidiStreamCall<TReq, TResp>>();
		if (OnMessage)
		{
			Call->OnMessage().AddLambda([OnMessage = MoveTemp(OnMessage)](const TResp& Message) { OnMessage(Message); });
		}
		Call->Start(Channel, Path, Options);
		return Call;
	}
}
