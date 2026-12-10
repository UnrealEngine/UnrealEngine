// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"
#include "GrpcCore/GrpcTransportRegistry.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcStatus.h"
#include "Containers/Ticker.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc
{
class FGrpcLoopbackTransport;

// In-memory client stream for the loopback transport. The CLIENT side records everything the call
// layer sends (so tests can assert on it) and exposes a test-facing PUSH API to feed server-side
// responses back. All client-facing delegates fire on the next FTSTicker tick, exercising the same
// async / TFuture path a real backend would use. This is the only IGrpcClientStream in GrpcCore
// itself (GrpcCoreNghttp2 has its own); it contains no socket/TLS/HTTP2 code.
class FGrpcLoopbackStream : public IGrpcClientStream
{
public:
	GRPCCORE_API FGrpcLoopbackStream(const FString& InAuthority, const FString& InScheme, const FString& InPath, const FGrpcMetadata& InRequestHeaders);
	GRPCCORE_API virtual ~FGrpcLoopbackStream();

	// --- IGrpcClientStream ---
	virtual FOnHeaders& OnHeaders() override { return OnHeadersDelegate; }
	virtual FOnMessageBytes& OnMessageBytes() override { return OnMessageBytesDelegate; }
	virtual FOnClosed& OnClosed() override { return OnClosedDelegate; }
	using IGrpcClientStream::SendMessage; // keeps the TArray&& overload (default forwards here) visible
	GRPCCORE_API virtual bool SendMessage(TArrayView<const uint8> FramedBytes) override;
	GRPCCORE_API virtual void SendWritesDone() override;
	GRPCCORE_API virtual void Cancel() override;
	virtual bool IsOpen() const override { return bOpen; }

	// --- test-facing server-side push API (delivered to client delegates next FTSTicker tick) ---
	GRPCCORE_API void PushResponseHeaders(const FGrpcMetadata& Headers);
	GRPCCORE_API void PushResponseMessage(TArrayView<const uint8> FramedBytes); // bytes already EncodeFrame'd
	GRPCCORE_API void PushClose(EGrpcStatus Status, const FGrpcMetadata& Trailers);

	// --- assertions ---
	const TArray<TArray<uint8>>& GetSentMessages() const { return SentMessages; }
	bool DidSendWritesDone() const { return bWritesDone; }
	bool WasCancelled() const { return bCancelled; }

	// Request data captured at StartStream, for handler/test inspection.
	const FString& GetPath() const { return Path; }
	const FGrpcMetadata& GetRequestHeaders() const { return RequestHeaders; }

private:
	// Schedules Work to run on the next FTSTicker tick (next-frame async semantics).
	GRPCCORE_API void DeferToNextTick(TFunction<void()> Work);

	FString Authority;
	FString Scheme;
	FString Path;
	FGrpcMetadata RequestHeaders;

	FOnHeaders OnHeadersDelegate;
	FOnMessageBytes OnMessageBytesDelegate;
	FOnClosed OnClosedDelegate;

	TArray<TArray<uint8>> SentMessages;
	bool bOpen = true;
	bool bWritesDone = false;
	bool bCancelled = false;
	bool bClosedDelivered = false;
};

// In-memory transport backend. StartStream creates an FGrpcLoopbackStream and (on the next tick)
// invokes the matching handler so the test acts as the "server". Backend name "loopback",
// thread policy GameThread.
class FGrpcLoopbackTransport : public IGrpcTransport
{
public:
	// Handler signature: invoked with the requested path, request headers, and the stream to drive.
	using FHandler = TFunction<void(const FString& Path, const FGrpcMetadata& Headers, TSharedRef<FGrpcLoopbackStream> Stream)>;

	static GRPCCORE_API TSharedRef<FGrpcLoopbackTransport> Create();

	// Catch-all handler used when no path-specific handler is registered.
	GRPCCORE_API void SetHandler(FHandler Handler);

	// Path-specific handler (takes precedence over the catch-all for an exact path match).
	GRPCCORE_API void SetHandlerForPath(const FString& Path, FHandler Handler);

	// --- IGrpcTransport ---
	virtual FString GetBackendName() const override { return TEXT("loopback"); }
	GRPCCORE_API virtual TSharedRef<IGrpcClientStream> StartStream(const FString& Authority, const FString& Scheme, const FString& Path, const FGrpcMetadata& RequestHeaders) override;
	// In-memory backend: always "connected", no pool/keepalive. State never changes after construction.
	virtual EGrpcConnectivityState GetConnectivityState() const override { return EGrpcConnectivityState::Ready; }
	virtual FOnConnectivityStateChanged& OnConnectivityStateChanged() override { return ConnectivityStateChangedDelegate; }
	// Nothing to connect: the loopback is always Ready (WaitForReady resolves at once).
	virtual bool ConnectIfIdle(const FString& /*Authority*/, const FString& /*Scheme*/) override { return true; }
	virtual EGrpcThreadPolicy GetThreadPolicy() const override { return EGrpcThreadPolicy::GameThread; }

private:
	FHandler CatchAllHandler;
	TMap<FString, FHandler> PathHandlers;
	FOnConnectivityStateChanged ConnectivityStateChangedDelegate; // never broadcast: loopback is always Ready
};

// Registry factory for the loopback backend (name "loopback", priority 0, fresh transport per call). Selected
// only by name: the registry never picks it as the default backend.
class FGrpcLoopbackTransportFactory : public IGrpcTransportFactory
{
public:
	static GRPCCORE_API TSharedRef<FGrpcLoopbackTransportFactory> Create();

	virtual FString GetBackendName() const override { return TEXT("loopback"); }
	virtual int32 GetPriority() const override { return 0; }
	// Loopback has no real connection, so the connection-reuse/keepalive policy is ignored.
	virtual TSharedRef<IGrpcTransport> CreateTransport(const FGrpcConnectionPolicy& /*Policy*/) override { return FGrpcLoopbackTransport::Create(); }
};
}
