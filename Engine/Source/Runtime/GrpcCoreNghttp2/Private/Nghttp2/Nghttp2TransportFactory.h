// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcTransportRegistry.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc::Nghttp2
{

// Registry factory for the nghttp2 backend. Name "nghttp2", priority 100 (> loopback's 0), so it wins
// default backend selection when a channel names no backend. CreateTransport makes an
// FNghttp2Transport with the channel's connection policy (default FSocket byte-transport factory).
//
// NOTE: CreateTransport receives only the policy (per IGrpcTransportFactory). The authority/scheme are
// supplied by FGrpcChannel via the transport's StartStream args; the transport derives Host/Port from
// the first StartStream's authority (which the channel pins). To support that, the transport is created
// authority-agnostic and pinned on first use.
class FNghttp2TransportFactory : public IGrpcTransportFactory
{
public:
	static TSharedRef<FNghttp2TransportFactory> Create();

	virtual FString GetBackendName() const override { return TEXT("nghttp2"); }
	virtual int32 GetPriority() const override { return 100; }
	virtual TSharedRef<IGrpcTransport> CreateTransport(const FGrpcConnectionPolicy& Policy) override;
};

} // namespace UE::Grpc::Nghttp2
