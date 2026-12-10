// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// GrpcCoreNghttp2 runtime module. A concrete IGrpcTransport backend for GrpcCore over
// nghttp2 + OpenSSL(ALPN "h2") + FSocket. It reuses HTTP/2 connections in a bounded pool,
// multiplexing RPCs as streams with keepalive, idle close, GOAWAY drain, and reconnect backoff.
// The backend is selected through FGrpcTransportRegistry by name "nghttp2" (priority 100).
// This is the only Public header.

GRPCCORENGHTTP2_API DECLARE_LOG_CATEGORY_EXTERN(LogGrpcNghttp2, Log, All);
