// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcCallOptions.h"
#include "GrpcCore/GrpcExecutionContext.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcStatus.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

// Abstract, platform-pluggable gRPC transport, modeled on the engine HTTP module's per-platform
// backends (IHttpRequest + factory/registry under Online/HTTP/Private/{Curl,WinHttp,Apple,...}).
//
// GrpcCore ships this interface plus an in-memory loopback backend (tests only, selected only by
// explicit name). The default backend is nghttp2 (GrpcCoreNghttp2, registered at priority 100) over
// FSocket/ISocketSubsystem + OpenSSL; consoles register their own backend without changing GrpcCore.
// A backend may pump on its own thread and post connectivity events to the game thread. Results
// surface asynchronously via delegates; the call layer adapts those to TFuture.
//
// FRAMING OWNERSHIP (FROZEN): the CALL LAYER owns gRPC framing. SendMessage receives bytes that are
// already EncodeFrame'd. On receive, the transport delivers RAW de-multiplexed HTTP/2 DATA bytes via
// OnMessageBytes; the call layer feeds them to a per-stream FGrpcFrameReader that emits whole
// messages. The transport stays gRPC-framing-agnostic.
//
// CONNECTION REUSE / MULTIPLEXING (CONTRACT — backends MUST obey):
// A transport instance serves a SINGLE target authority and MUST reuse a persistent HTTP/2
// connection for that authority, multiplexing every RPC as a new HTTP/2 STREAM over it. A backend
// MUST NOT open a new TCP/TLS connection per RPC. When a connection reaches the peer's advertised
// SETTINGS_MAX_CONCURRENT_STREAMS, the backend either queues the new stream or grows a small
// subchannel POOL (per FGrpcConnectionPolicy) — it never falls back to connection-per-request.
// Connections are kept healthy with HTTP/2 PING keepalives and re-established transparently across
// idle drops / GOAWAY, without the FGrpcChannel or generated stubs observing the churn. StartStream
// is therefore cheap and non-blocking: it admits a stream onto a ready/connecting connection (or
// queues it) and reports progress via the returned stream's delegates.

namespace UE::Grpc
{
// Connectivity state of a transport's connection pool to its authority. Mirrors gRPC ConnectivityState.
enum class EGrpcConnectivityState : uint8
{
	Idle             = 0, // no active connection; will connect lazily on first RPC
	Connecting       = 1, // establishing TCP/TLS/HTTP2 (or re-establishing)
	Ready            = 2, // >=1 pooled connection ready to carry streams
	TransientFailure = 3, // last attempt failed; backing off and will retry
	Shutdown         = 4, // transport shut down; no further streams admitted
};

GRPCCORE_API const TCHAR* LexToString(EGrpcConnectivityState State);

// Where a backend runs its pumps (connection and transport work). Call completions are chosen separately
// (EGrpcCompletionThread, game thread by default). Loopback runs on the game thread (FTSTicker).
enum class EGrpcThreadPolicy : uint8
{
	GameThread      = 0,
	TransportThread = 1,
};

// Connection-pool / keepalive policy a channel hands to its transport. Encodes the gRPC connection
// best practices the transport must enforce; the loopback backend ignores it. Keepalive defaults follow the
// grpc-core client (keepalive off; 20 s ack timeout when enabled); the rest are this transport's choices.
// Consumers that need keepalive enable it (a client that mirrors the legacy libgrpc channel args:
// 30 s interval, 10 s timeout, pings without calls).
struct FGrpcConnectionPolicy
{
	// Send an HTTP/2 PING if no frame has been received for this long (<=0 disables keepalive, the default,
	// as grpc-core's client GRPC_ARG_KEEPALIVE_TIME_MS default).
	double KeepAliveIntervalSeconds = 0.0;
	// Treat the connection as dead if a keepalive PING is unacknowledged within this long (grpc-core default).
	double KeepAliveTimeoutSeconds = 20.0;
	// Close (and lazily re-open) a connection idle (no active streams) for longer than this (<=0 = never).
	double IdleTimeoutSeconds = 300.0;
	// Soft cap on concurrent streams per connection before the pool grows. The effective limit is
	// min(this, peer SETTINGS_MAX_CONCURRENT_STREAMS).
	int32 MaxConcurrentStreamsPerConnection = 100;
	// Upper bound on pooled connections to one authority (subchannels). Streams queue when all are full.
	int32 MaxConnections = 4;
	// Permit keepalive PINGs while no RPC is in flight (grpc keepalive_permit_without_calls).
	bool bKeepAliveWithoutCalls = false;
	// Bounded per-connection queue when all subchannels are at their stream limit.
	int32 MaxPendingStreamsPerConnection = 100;
	// gRPC connection-backoff defaults (seconds); jitter is a fractional range (+/- Jitter).
	double InitialReconnectBackoffSeconds = 1.0;
	double ReconnectBackoffMultiplier = 1.6;
	double ReconnectBackoffJitter = 0.2;
	double MaxReconnectBackoffSeconds = 120.0;
	double MinConnectTimeoutSeconds = 20.0;
	// Additional trusted CA certificates in PEM format (appended to the engine SSL root set).
	FString TrustedCaCertificatesPem;
	// Allowed leaf certificate SPKI SHA-256 digests, base64 encoded. Empty disables pinning.
	TArray<FString> PinnedSpkiSha256;
	// Opt in to unencrypted HTTP/2 for local development. Set FGrpcChannelParams::Scheme to "http".
	bool bUsePlaintext = false;

	// Where the backend runs its pumps. Default: TransportThread (one shared GrpcTransportThread per process).
	// GameThread is an opt-in (pumps run in game-thread tickers). The nghttp2 backend honors the policy subject
	// to the Grpc.TransportThread console variable (0 forces GameThread, 1 forces TransportThread), the
	// -GrpcTransportThread=<0|1> switch (same meaning, beats the console variable) and multithreading
	// support (no multithreading: GameThread). On a platform without a socket readiness wait (no BSD poll() or
	// select(), e.g. some consoles) the transport thread runs a polling loop (Grpc.TransportThread.PollIntervalMs, 5 ms
	// while connections are active by default there, 50 ms idle); the policy is not downgraded. The chosen mode and
	// the reason are logged once (LogGrpcNghttp2). Call completions stay on the game thread by default
	// (FGrpcCallOptions::CompletionThread). If the transport is created off the game thread before the Sockets (and SSL, for TLS) modules
	// were loaded, it falls back to GameThread mode with a one-time warning (those modules cannot first-load
	// on the transport thread).
	// Throughput note: the nghttp2 backend reads at most 256 KiB per connection per pump pass (fairness and a
	// bounded game-thread cost). The transport thread runs the next pass at once; in GameThread mode a pass runs
	// once per tick, so one connection receives at most about 256 KiB per frame (about 15 MB/s at 60 fps). Use
	// TransportThread for large streams.
	// GetThreadPolicy() on the transport reports the mode actually used.
	EGrpcThreadPolicy ThreadPolicy = EGrpcThreadPolicy::TransportThread;
};

// One RPC == one HTTP/2 stream. Created by IGrpcTransport::StartStream. Held via TSharedRef.
class IGrpcClientStream : public TSharedFromThis<IGrpcClientStream, ESPMode::ThreadSafe>
{
public:
	virtual ~IGrpcClientStream() = default;

	// Single-cast delegates: one owner (the call layer) consumes each stream event. The engine has no
	// DECLARE_TS_DELEGATE_* single-cast variant — the standard DECLARE_DELEGATE_* produces a TDelegate
	// whose storage is thread-safe; loopback fires these on the game thread (FTSTicker).
	// Fired once when response (initial) headers arrive.
	DECLARE_DELEGATE_OneParam(FOnHeaders, const FGrpcMetadata& /*ResponseHeaders*/);
	// Fired for each chunk of raw HTTP/2 DATA bytes (NOT de-framed — see framing-ownership note).
	DECLARE_DELEGATE_OneParam(FOnMessageBytes, TArrayView<const uint8> /*RawDataChunk*/);
	// Fired exactly once when the stream closes, carrying the gRPC status and trailing metadata.
	DECLARE_DELEGATE_TwoParams(FOnClosed, EGrpcStatus /*Status*/, const FGrpcMetadata& /*Trailers*/);

	virtual FOnHeaders& OnHeaders() = 0;
	virtual FOnMessageBytes& OnMessageBytes() = 0;
	virtual FOnClosed& OnClosed() = 0;

	// Enqueues already-framed (EncodeFrame'd) bytes for transmission. Returns false if the stream is
	// not open.
	virtual bool SendMessage(TArrayView<const uint8> FramedBytes) = 0;

	// As above, but hands over the buffer so a backend can queue it without a copy. The default
	// forwards to the TArrayView overload. Derived classes that override only one overload should add
	// `using IGrpcClientStream::SendMessage;` so the other stays visible.
	virtual bool SendMessage(TArray<uint8>&& FramedBytes)
	{
		return SendMessage(TArrayView<const uint8>(FramedBytes));
	}

	// Client half-close: no more messages will be sent on this stream.
	virtual void SendWritesDone() = 0;

	// Aborts the stream (RST_STREAM). OnClosed fires with EGrpcStatus::Cancelled.
	virtual void Cancel() = 0;

	virtual bool IsOpen() const = 0;
};

// A transport backend: opens streams to a target authority. Stateless w.r.t. gRPC framing.
class IGrpcTransport : public TSharedFromThis<IGrpcTransport, ESPMode::ThreadSafe>
{
public:
	virtual ~IGrpcTransport() = default;

	// "loopback", "nghttp2", or a console backend name.
	virtual FString GetBackendName() const = 0;

	// Admits a new RPC as an HTTP/2 STREAM, multiplexed onto this transport's reused connection pool
	// for the authority (see CONNECTION REUSE / MULTIPLEXING contract above). The standard pseudo-headers
	// (:method=POST, :scheme, :authority, :path) are added automatically, plus every entry of
	// RequestHeaders (the merged content-type/te/auth/grpc-timeout/custom headers from FGrpcCallOptions).
	// Non-blocking and NEVER opens a connection-per-call: if all pooled connections are at their stream
	// limit the stream is queued (or the pool grows) and its delegates fire once admitted. Results arrive
	// via the returned stream's delegates.
	virtual TSharedRef<IGrpcClientStream> StartStream(const FString& Authority, const FString& Scheme, const FString& Path, const FGrpcMetadata& RequestHeaders) = 0;

	// As above, with the thread the stream's delegates should fire on. The default ignores the choice
	// and forwards to the 4-arg overload (backends deliver on the game thread).
	virtual TSharedRef<IGrpcClientStream> StartStream(const FString& Authority, const FString& Scheme, const FString& Path, const FGrpcMetadata& RequestHeaders, EGrpcCompletionThread CompletionThread)
	{
		return StartStream(Authority, Scheme, Path, RequestHeaders);
	}

	// The execution context a call's completions run on for the given choice. Default: game thread.
	virtual TSharedRef<IGrpcExecutionContext> GetCompletionContext(EGrpcCompletionThread CompletionThread)
	{
		return GetGameThreadExecutionContext();
	}

	// Aggregate connectivity state across this transport's subchannel pool. Lets FGrpcChannel report
	// state and implement WaitForReady without per-call polling.
	virtual EGrpcConnectivityState GetConnectivityState() const = 0;

	// Fired whenever GetConnectivityState() changes (multicast: channel + diagnostics may observe). Fires on
	// the game thread; a backend that pumps on another thread posts it there.
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnConnectivityStateChanged, EGrpcConnectivityState /*NewState*/);
	virtual FOnConnectivityStateChanged& OnConnectivityStateChanged() = 0;

	// Asks the transport to start connecting when its pool is Idle (gRPC "try to connect"), so a caller can
	// wait for Ready before the first RPC (FGrpcChannel::WaitForReady). Authority and Scheme are the channel's,
	// as passed to StartStream; a backend that pins them on first use pins them here. Any thread; the attempt
	// itself is asynchronous (observe OnConnectivityStateChanged). Returns true when the request was accepted
	// (including a pool that is already connecting or ready, and this default for a backend that cannot connect
	// ahead of an RPC: it becomes Ready once a call connects it), false only when the backend rejects the request
	// and will not become Ready for it (for example a scheme the connection policy forbids). FGrpcChannel's
	// WaitForReady resolves false at once on false.
	virtual bool ConnectIfIdle(const FString& Authority, const FString& Scheme)
	{
		return true;
	}

	virtual EGrpcThreadPolicy GetThreadPolicy() const = 0;
};

// NOTE: ticking is an implementation detail. A backend that needs pumping registers its own FTSTicker
// delegate in its ctor / module startup (like FHttpThread/FHttpManager). The interface deliberately
// exposes NO Tick().
}
