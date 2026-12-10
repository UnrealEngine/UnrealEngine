// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcMetadata.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"

namespace UE::Grpc
{
// Which thread a call's completions (promise, stream delegates, deadline) run on. After the chosen completion
// context shut down (module shutdown), work posted to it is dropped and a dropped completion (for example a
// call resolved Unavailable or Cancelled) runs on the posting thread instead (see THREADING in GrpcCalls.h).
enum class EGrpcCompletionThread : uint8
{
	GameThread      = 0,
	TransportThread = 1,
};

// Per-call options. Translated into request headers by UE::Grpc::BuildRequestHeaders.
struct FGrpcCallOptions
{
	// When set, emitted as the 'grpc-timeout' header. Unset => no deadline header.
	TOptional<FTimespan> Deadline;

	// When non-empty, emitted as "authorization: Bearer <AuthToken>".
	FString AuthToken;

	// Additional caller-supplied request headers (merged after the standard ones). Keys the stack owns are
	// dropped (see UE::Grpc::BuildRequestHeaders).
	FGrpcMetadata Metadata;

	// Reserved: no compression codec is wired up yet, so it is ignored and every message is sent with the
	// compressed flag byte 0 (identity encoding).
	bool bCompress = false;

	// Where completions run. GameThread (default) batches them on FTSBackgroundableTicker. TransportThread runs
	// them inline on the transport thread, but only when the call's transport actually runs on one; otherwise it
	// silently falls back to the game thread: the loopback transport, a GameThread-mode transport (the default
	// policy), console variable Grpc.TransportThread=0 (or -GrpcTransportThread=0), or a platform without
	// multithreading.
	EGrpcCompletionThread CompletionThread = EGrpcCompletionThread::GameThread;

	// Formats an FTimespan as a gRPC 'grpc-timeout' value: a positive integer (<= 8 digits) followed
	// by a unit suffix (H hours, M minutes, S seconds, m milliseconds, u microseconds, n nanoseconds).
	// Chooses the largest unit that represents the duration exactly within 8 digits. When no unit is exact,
	// uses the finest unit whose rounded-up value fits in 8 digits (e.g. 1/3 s -> "333334u").
	static GRPCCORE_API FString FormatGrpcTimeout(const FTimespan& Deadline);
};
}
