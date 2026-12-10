// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/LowLevelMemTracker.h"

// GrpcCore runtime module. Provides a UE-native gRPC client foundation layered on ProtoCore:
// status/result/options/metadata types, gRPC message framing, status+header mapping, an abstract
// pluggable transport interface + factory/registry, FGrpcChannel, and the unary/server-streaming/
// bidi call templates. Built ON TOP of ProtoCore (RPC payloads are FProtoMessage subclasses).
//
// This module contains NO real wire transport (no nghttp2/FSocket/OpenSSL/TLS). The only concrete
// transport here is an in-memory loopback used by tests (selected only by explicit name). Real
// backends (GrpcCoreNghttp2 at priority 100 for desktop, certified console stacks) register their
// own IGrpcTransportFactory without editing this module.

GRPCCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogGrpcCore, Log, All);

// LLM tag for GrpcCore and GrpcCoreNghttp2 allocations (channel/transport/stream/pump). Compiled out when LLM is off.
LLM_DECLARE_TAG_API(GrpcCore, GRPCCORE_API);
