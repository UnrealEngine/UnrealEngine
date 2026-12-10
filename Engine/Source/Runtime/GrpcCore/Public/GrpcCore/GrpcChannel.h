// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"
#include "Async/Future.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc
{
struct FGrpcCallOptions;

// Channel construction parameters.
struct FGrpcChannelParams
{
	// Selects a registered transport backend by name. Empty => highest-priority registered backend other than
	// the in-memory "loopback" (which is only selected by name).
	FString BackendName;

	// HTTP/2 :scheme pseudo-header value for streams opened on this channel.
	FString Scheme = TEXT("https");

	// Connection-reuse / multiplexing / keepalive policy the channel hands to its transport. This is
	// where pool size and keepalive are tuned; the transport enforces it (the loopback ignores it).
	FGrpcConnectionPolicy ConnectionPolicy;
};

// A logical connection to a single target authority (host[:port]). Owns ONE transport backend whose
// connection (or small subchannel pool) is REUSED for every RPC on this channel — all calls are
// multiplexed as HTTP/2 streams, never connection-per-request (see IGrpcTransport's reuse contract).
// Share a single channel (TSharedRef) across all stubs/calls to a target; do NOT create one per call.
// FTSTicker-driven connection lifecycle/keepalive is the backend's concern (the channel holds no ticker).
class FGrpcChannel : public TSharedFromThis<FGrpcChannel>
{
public:
	// Creates a channel using the registry to resolve Params.BackendName. When no backend matches, the channel
	// still works but every call on it completes with Unavailable, its connectivity is Shutdown and WaitForReady
	// resolves false.
	static GRPCCORE_API TSharedRef<FGrpcChannel> Create(const FString& Authority, const FGrpcChannelParams& Params = FGrpcChannelParams());

	// Creates a channel over a caller-supplied transport (e.g. a test loopback).
	static GRPCCORE_API TSharedRef<FGrpcChannel> CreateWithTransport(const FString& Authority, TSharedRef<IGrpcTransport> Transport, const FGrpcChannelParams& Params = FGrpcChannelParams());

	const FString& GetAuthority() const { return Authority; }
	TSharedRef<IGrpcTransport> GetTransport() const { return Transport; }

	// Builds the standard + per-call request headers from Options and opens a transport stream for
	// Path (e.g. "/demo.v1.Greeter/Ping").
	GRPCCORE_API TSharedRef<IGrpcClientStream> StartCall(const FString& Path, const FGrpcCallOptions& Options);

	// Current connectivity of the underlying transport's connection pool.
	EGrpcConnectivityState GetConnectivityState() const { return Transport->GetConnectivityState(); }

	// Resolves true once the transport reaches Ready, or false on timeout (TimeoutSeconds <= 0 waits
	// indefinitely), when the transport reports Shutdown, or when the transport is destroyed first (for example
	// the channel was released during an untimed wait: the wait then resolves on the thread that releases the
	// transport). Resolves immediately (on the caller) if already Ready or Shutdown. Later Ready / Shutdown broadcasts and
	// the timeout resolve it on the game thread. Lets callers gate the first RPC on a live
	// connection instead of paying connect latency inside the call (gRPC "wait-for-ready"). An idle transport
	// is asked to connect (IGrpcTransport::ConnectIfIdle with this channel's authority and scheme); a backend
	// that cannot connect ahead of an RPC becomes Ready only once a call connects it, and one that rejects the
	// request (ConnectIfIdle returns false, e.g. a scheme its policy forbids) resolves false at once. The connectivity binding
	// is removed (deferred to the game-thread context) once the wait resolves or times out.
	GRPCCORE_API TFuture<bool> WaitForReady(double TimeoutSeconds = 0.0);

private:
	GRPCCORE_API FGrpcChannel(const FString& InAuthority, TSharedRef<IGrpcTransport> InTransport, const FGrpcChannelParams& InParams);

	FString Authority;
	TSharedRef<IGrpcTransport> Transport;
	FGrpcChannelParams Params;
};
}
