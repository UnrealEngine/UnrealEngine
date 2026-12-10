// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nghttp2/Nghttp2TransportFactory.h"
#include "Nghttp2/Nghttp2Transport.h"

namespace UE::Grpc::Nghttp2
{

TSharedRef<FNghttp2TransportFactory> FNghttp2TransportFactory::Create()
{
	return MakeShared<FNghttp2TransportFactory>();
}

TSharedRef<IGrpcTransport> FNghttp2TransportFactory::CreateTransport(const FGrpcConnectionPolicy& Policy)
{
	return FNghttp2Transport::Create(Policy);
}

} // namespace UE::Grpc::Nghttp2
