// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcExecutionContext.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/IGrpcTransport.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{
class FNghttp2Stream;
class FNghttp2Transport;
class IGrpcPumpHost;

// ---------------------------------------------------------------------------------------------------
// FNghttp2StreamProxy: the IGrpcClientStream FNghttp2Transport hands out in TransportThread mode. The real
// FNghttp2Stream lives on the transport thread; the proxy turns calls into commands and forwards the real
// stream's events to the completion context chosen at StartStream.
//
// THREADING
// - Any thread: SendMessage, SendWritesDone, Cancel, IsOpen. Each command is posted to the transport
//   thread (FIFO per producer, behind the StartStream command) and runs against the real stream there.
//   SendMessage(TArray&&) moves the bytes into the command; the TArrayView overload copies once.
// - Completion context only: OnHeaders / OnMessageBytes / OnClosed fire there. Bind them on the
//   completion context, or before that context can run an event for this stream (for example on the
//   thread that called StartStream when it is the completion context). The GrpcCalls templates start and
//   bind on the completion context.
// - Transport thread only: FTransportSide (the real stream). Shared with the queued commands.
// - Atomics: bOpen (IsOpen; cleared when the close is delivered), bClosed (first close wins, so OnClosed
//   fires exactly once even when a cancel races completion), bWritesDone / bCancelRequested (local fast
//   paths: SendMessage fails after either, repeated SendWritesDone / Cancel post nothing). Once Cancel()
//   set bCancelRequested, headers and data still in flight to the completion context are dropped and the
//   single OnClosed reports Cancelled (what GameThread mode does after Cancel() returns).
//
// LIFETIME
// - Events capture the proxy weakly and are dropped if it is gone. A transport-thread completion context
//   runs them inline on the transport thread; any other context gets a posted copy (data chunks copied).
// - Commands capture the transport side, not the proxy: releasing the proxy does not cancel the RPC
//   (same as GameThread mode, where the connection keeps the stream until it completes).
// - The StartStream command holds the transport weakly; if the transport is gone when it runs, the proxy
//   closes with Unavailable. If the stopped transport thread refuses or drops the command, its dropped path
//   closes the proxy with Unavailable (posted, so the caller binds its delegates first). Other commands
//   (send, half-close, cancel) may be dropped after the stop: the stop hook already closed the real stream.
// - Close delivery never strands a call: a close the completion context refuses (transport thread stopped,
//   game-thread context shut down) is handed to the game-thread context, and delivered inline only when that
//   one refuses too. The completion context is gone in both cases, so nothing else runs the call's state.
// RECEIVE BACKPRESSURE
// - A data chunk delivered inline (transport-thread completion context) is acknowledged by the connection right
//   away. A chunk posted to another completion context is acknowledged (nghttp2_session_consume, via a command
//   posted back to the transport thread) only after that context ran or dropped the delivery. Until then it counts
//   against the stream window (GrpcRecvWindowSize) and the connection window, so a completion context that stops
//   draining bounds what the server can push instead of growing its queue without limit. The ack captures the
//   transport host and the connection weakly: it never keeps the transport thread alive.
// ---------------------------------------------------------------------------------------------------
class FNghttp2StreamProxy final : public IGrpcClientStream
{
public:
	// Any thread. Returns immediately and posts the StartStream command to TransportHost.
	static TSharedRef<FNghttp2StreamProxy> Start(
		const TSharedRef<FNghttp2Transport>& Transport,
		const TSharedRef<IGrpcPumpHost>& TransportHost,
		const TSharedRef<IGrpcExecutionContext>& CompletionContext,
		const FString& Authority, const FString& Scheme, const FString& Path, const FGrpcMetadata& RequestHeaders);

	virtual ~FNghttp2StreamProxy() override;

	// --- IGrpcClientStream ---
	virtual FOnHeaders& OnHeaders() override { return OnHeadersDelegate; }
	virtual FOnMessageBytes& OnMessageBytes() override { return OnMessageBytesDelegate; }
	virtual FOnClosed& OnClosed() override { return OnClosedDelegate; }
	virtual bool SendMessage(TArrayView<const uint8> FramedBytes) override;
	virtual bool SendMessage(TArray<uint8>&& FramedBytes) override;
	virtual void SendWritesDone() override;
	virtual void Cancel() override;
	virtual bool IsOpen() const override { return bOpen.load(std::memory_order_acquire); }

private:
	// Transport thread only.
	struct FTransportSide
	{
		TSharedPtr<FNghttp2Stream> Stream; // null until the StartStream command ran (or if it failed)
	};

	FNghttp2StreamProxy(const TSharedRef<IGrpcPumpHost>& InTransportHost, const TSharedRef<IGrpcExecutionContext>& InCompletionContext);

	// Transport thread: forwards the real stream's events to the completion context.
	// Data posted to Context is acknowledged to the HTTP/2 flow control (FNghttp2Connection::ConsumeReceivedBytes, posted
	// to WeakHost) only once Context delivered or dropped it: see RECEIVE BACKPRESSURE.
	static void BindForwarders(FNghttp2Stream& Real, const TWeakPtr<FNghttp2StreamProxy>& WeakProxy, const TSharedRef<IGrpcExecutionContext>& Context, const TWeakPtr<IGrpcPumpHost>& WeakHost);
	static void ForwardClosed(const TWeakPtr<FNghttp2StreamProxy>& WeakProxy, const TSharedRef<IGrpcExecutionContext>& Context, EGrpcStatus Status, const FGrpcMetadata& Trailers);
	// Any thread: posts the close to Context (never inline) with the fallback described in LIFETIME.
	static void PostClosed(const TWeakPtr<FNghttp2StreamProxy>& WeakProxy, const TSharedRef<IGrpcExecutionContext>& Context, EGrpcStatus Status, const FGrpcMetadata& Trailers);

	// Completion context.
	void DeliverHeaders(const FGrpcMetadata& Headers);
	void DeliverBytes(TArrayView<const uint8> Bytes);
	void DeliverClosed(EGrpcStatus Status, const FGrpcMetadata& Trailers);

	// Any thread: posts Command(Side) to the transport thread.
	void PostCommand(TUniqueFunction<void(FTransportSide&)> Command);

	FOnHeaders OnHeadersDelegate;
	FOnMessageBytes OnMessageBytesDelegate;
	FOnClosed OnClosedDelegate;

	TSharedRef<FTransportSide, ESPMode::ThreadSafe> Side;
	TSharedRef<IGrpcPumpHost> TransportHost;
	TSharedRef<IGrpcExecutionContext> CompletionContext;

	std::atomic<bool> bOpen{true};
	std::atomic<bool> bClosed{false};
	std::atomic<bool> bWritesDone{false};
	std::atomic<bool> bCancelRequested{false};
};

} // namespace UE::Grpc::Nghttp2
