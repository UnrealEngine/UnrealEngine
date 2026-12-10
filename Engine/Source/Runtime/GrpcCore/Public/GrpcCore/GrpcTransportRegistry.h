// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc
{
// Creates IGrpcTransport instances for a named backend.
class IGrpcTransportFactory
{
public:
	virtual ~IGrpcTransportFactory() = default;

	// The backend name this factory produces (e.g. "loopback").
	virtual FString GetBackendName() const = 0;

	// Highest priority wins when a channel does not name a backend explicitly.
	virtual int32 GetPriority() const = 0;

	// Creates a transport for one authority, applying the channel's connection-reuse/keepalive policy.
	virtual TSharedRef<IGrpcTransport> CreateTransport(const FGrpcConnectionPolicy& Policy) = 0;
};

// Global registry of transport factories. Mirrors HTTP's per-platform backend selection: each backend
// lives in its own Private/<Backend>/ (or platform extension) and registers a factory at module
// startup. GrpcCore registers the loopback factory so tests can select it by name ("loopback"); it is never
// the default. Real/console backends register factories WITHOUT editing GrpcCore. Thread-safe.
class FGrpcTransportRegistry
{
public:
	static GRPCCORE_API FGrpcTransportRegistry& Get();

	GRPCCORE_API void RegisterFactory(TSharedRef<IGrpcTransportFactory> Factory);
	GRPCCORE_API void UnregisterFactory(const FString& BackendName);

	// The in-memory test backend's name. It is never picked for an empty BackendName (only by name).
	static GRPCCORE_API const TCHAR* const LoopbackBackendName;

	// Finds the factory for BackendName. An empty BackendName returns the highest-priority factory other than
	// the loopback. Returns nullptr if no match.
	GRPCCORE_API TSharedPtr<IGrpcTransportFactory> FindFactory(const FString& BackendName) const;

	// Creates a transport for BackendName ("" => highest priority, never the loopback), applying the connection
	// policy. Returns nullptr (and logs a Warning) if no factory matches, in every build configuration.
	GRPCCORE_API TSharedPtr<IGrpcTransport> CreateTransport(const FString& BackendName, const FGrpcConnectionPolicy& Policy = FGrpcConnectionPolicy()) const;

	GRPCCORE_API bool HasAnyFactory() const;

private:
	TArray<TSharedRef<IGrpcTransportFactory>> Factories;
	mutable FCriticalSection Lock;
};
}
