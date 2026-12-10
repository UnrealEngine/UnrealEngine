// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"
#include "ByteTransport/IGrpcByteTransport.h"
#include "Threading/GrpcPumpHost.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{

class FNghttp2Connection;
class FNghttp2Stream;
class FGrpcTransportThread;

// ---------------------------------------------------------------------------------------------------
// FNghttp2Transport serves one authority with a bounded pool of reusable HTTP/2 connections.
// Connections are created lazily or when peer stream capacity is exhausted. Failed connections
// reconnect with pump-host-driven backoff; GOAWAY connections drain while new calls use a replacement.
//
// THREADING: GameThread mode runs everything on the game thread. In TransportThread mode the transport
// state (Connections, backoff, authority pin) and every connection are touched only on the transport
// thread: StartStream (any thread) returns an FNghttp2StreamProxy and posts the real start, the pump runs
// there, and a destructor that runs elsewhere hands the connections to the transport thread for shutdown.
// LIFETIME (TransportThread mode): a stop hook on the transport thread shuts every connection down when the
// thread stops (module shutdown), so each stream still open closes with Unavailable and its call completes.
// A destructor that finds the thread stopped waits for its loop to exit and then shuts the connections down
// itself (nothing else touches them any more).
// Connectivity in TransportThread mode: the transport thread keeps an atomic cached aggregate state, which
// GetConnectivityState returns on any thread, and OnConnectivityStateChanged broadcasts are posted to the
// game-thread execution context (in order, with the state at the time of the change). GameThread mode
// computes the state from the pool and broadcasts inline, as before.
//
// TESTABILITY: the byte-transport is resolved via a settable factory (SetByteTransportFactory). The
// default makes the real FSocketByteTransport; tests inject an in-memory pipe so a full RPC runs with
// no sockets/TLS.
// ---------------------------------------------------------------------------------------------------
class FNghttp2Transport : public IGrpcTransport
{
public:
	// Resolves a byte-transport for the given target. Substituted by tests via SetByteTransportFactory.
	using FByteTransportFactory = TFunction<TSharedRef<IGrpcByteTransport, ESPMode::ThreadSafe>(
		const FString& Host, uint16 Port, const FString& Authority)>;

	// Creates an authority-agnostic transport (the registry factory has only the policy). The authority
	// and scheme are pinned on the first StartStream or ConnectIfIdle (the channel supplies them there).
	// Authority is then parsed into Host + Port (default 443).
	static TSharedRef<FNghttp2Transport> Create(const FGrpcConnectionPolicy& InPolicy);

	virtual ~FNghttp2Transport() override;

	// Overrides the byte-transport factory used to create the connection's byte-transport. Must be set
	// before the first StartStream (i.e. before the connection is created). The default makes a real
	// FSocketByteTransport.
	void SetByteTransportFactory(FByteTransportFactory InFactory) { ByteTransportFactory = MoveTemp(InFactory); }

	// --- IGrpcTransport ---
	virtual FString GetBackendName() const override { return TEXT("nghttp2"); }
	virtual TSharedRef<IGrpcClientStream> StartStream(const FString& InAuthority, const FString& InScheme, const FString& Path, const FGrpcMetadata& RequestHeaders) override;
	// TransportThread mode: any thread; returns a proxy whose delegates fire on CompletionThread's context.
	// GameThread mode: the 4-arg path (delegates on the game thread).
	virtual TSharedRef<IGrpcClientStream> StartStream(const FString& InAuthority, const FString& InScheme, const FString& Path, const FGrpcMetadata& RequestHeaders, EGrpcCompletionThread CompletionThread) override;
	// The transport thread's context for TransportThread completion in TransportThread mode, else the
	// game-thread context.
	virtual TSharedRef<IGrpcExecutionContext> GetCompletionContext(EGrpcCompletionThread CompletionThread) override;
	virtual EGrpcConnectivityState GetConnectivityState() const override;
	virtual FOnConnectivityStateChanged& OnConnectivityStateChanged() override { return ConnectivityStateChangedDelegate; }
	virtual EGrpcThreadPolicy GetThreadPolicy() const override { return bUseTransportThread ? EGrpcThreadPolicy::TransportThread : EGrpcThreadPolicy::GameThread; }
	// Any thread. Rejects (false, logged) a scheme the connection policy forbids; otherwise runs
	// ConnectIfIdleOnOwningThread inline on the owning thread or posts it there, and returns true.
	virtual bool ConnectIfIdle(const FString& InAuthority, const FString& InScheme) override;

	// Owning thread only (game thread in GameThread mode, transport thread in TransportThread mode): pins
	// the authority, picks a connection and opens the real stream. Used by StartStream and the proxy.
	TSharedRef<FNghttp2Stream> StartStreamOnOwningThread(const FString& InAuthority, const FString& InScheme, const FString& Path, const FGrpcMetadata& RequestHeaders);

private:
	FNghttp2Transport(const FGrpcConnectionPolicy& InPolicy, TSharedRef<IGrpcPumpHost> InPumpHost, TSharedPtr<IGrpcExecutionContext> InTransportContext);

	// Parses Authority ("host" or "host:port") into Host + Port (default 443).
	void ParseAuthority();

	// Any thread (Policy is immutable): true when InScheme matches Policy.bUsePlaintext ("http" with
	// plaintext, "https" without).
	bool IsSchemeAllowedByPolicy(const FString& InScheme) const;

	// Owning thread: pins the authority/scheme if needed (a mismatch with the pinned pair is logged and
	// ignored), then opens a connection when the pool has none that accepts streams and no reconnect is
	// pending (a pending reconnect connects on its own).
	void ConnectIfIdleOnOwningThread(const FString& InAuthority, const FString& InScheme);

	// Returns a connection that can accept a NEW stream: reuses an accepting connection with spare
	// concurrent-stream capacity; reaps terminal (idle/GOAWAY-drained) connections; grows the subchannel
	// pool (up to Policy.MaxConnections) when the existing ones are full or draining. Creation resolves
	// the byte-transport via the factory.
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> AcquireConnectionForNewStream();

	// Creates and registers a fresh connection (one subchannel).
	TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe> CreateConnection();

	// Owning thread: removes the connections matching Pred from the pool, then shuts them down. Shutdown()
	// re-enters through OnStateChanged -> RefreshConnectivityState, which walks Connections, so it must not
	// run while the pool is being compacted.
	void RemoveAndShutdownConnections(TFunctionRef<bool(const FNghttp2Connection&)> Pred);
	// Transport thread, from the thread's stop hook: shuts every connection down, live streams Unavailable.
	void ShutdownForTransportThreadStop();

	// Owning thread: aggregates the pool's connectivity state.
	EGrpcConnectivityState ComputeConnectivityState() const;
	// Owning thread: recomputes the state, stores it in CachedConnectivityState and returns it.
	EGrpcConnectivityState RefreshConnectivityState();
	// Owning thread: fires OnConnectivityStateChanged inline (GameThread mode) or on the game-thread
	// execution context (TransportThread mode).
	void BroadcastConnectivityState(EGrpcConnectivityState State);
	// Owning thread (a connection's OnTooManyPings): doubles KeepAliveIntervalSeconds (capped, see
	// GrpcMaxKeepAliveBackoffIntervalSeconds) and logs; later connections use the new interval.
	void BackOffKeepAliveAfterTooManyPings();
	bool Tick(float DeltaTime);

	bool bAuthorityPinned = false;
	FString Authority;
	FString Scheme;
	FString Host;
	uint16 Port = 443;
	FGrpcConnectionPolicy Policy;

	FByteTransportFactory ByteTransportFactory;
	// The subchannel pool for this authority. Usually one connection; grows for capacity (pool) and
	// transiently holds a draining (post-GOAWAY) connection alongside its replacement.
	TArray<TSharedRef<FNghttp2Connection, ESPMode::ThreadSafe>> Connections;

	FOnConnectivityStateChanged ConnectivityStateChangedDelegate;
	// Written on the owning thread whenever the pool or a connection's state changes; read on any thread
	// by GetConnectivityState in TransportThread mode.
	std::atomic<EGrpcConnectivityState> CachedConnectivityState{EGrpcConnectivityState::Idle};
	// Runs the transport pump and every connection pump (game thread FTSTicker or the transport thread).
	TSharedRef<IGrpcPumpHost> PumpHost;
	bool bUseTransportThread = false;
	// TransportThread mode: the transport thread's execution context (never keeps the thread alive; the
	// pump host does). Null in GameThread mode.
	TSharedPtr<IGrpcExecutionContext> TransportContext;
	// TransportThread mode: the thread itself (the pump host holds it too), for TryPost, the stop hook and the
	// destructor's wait. Null in GameThread mode. Immutable after Create.
	TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> TransportThread;
	FDelegateHandle StopHookHandle;
	FDelegateHandle PumpHandle;
	double LastPumpNow = 0.0;
	double ReconnectDelayRemaining = 0.0;
	double NextReconnectBackoff = 1.0;
	double CurrentAttemptBackoff = 1.0;
	bool bReconnectPending = false;
	// Consecutive failed attempts since a connection last reached Ready (owning thread); drives the failure log level.
	int32 ConsecutiveFailedAttempts = 0;
	// Owning thread. Keepalive interval for new connections: Policy.KeepAliveIntervalSeconds, doubled on each
	// GOAWAY too_many_pings. Lives on the transport so it survives reconnects (connections are replaced).
	double KeepAliveIntervalSeconds = 0.0;
};

} // namespace UE::Grpc::Nghttp2
