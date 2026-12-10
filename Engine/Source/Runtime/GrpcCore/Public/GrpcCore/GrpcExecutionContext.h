// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc
{
// Opaque handle to a timer armed on an IGrpcExecutionContext. Id == 0 means "no timer".
struct FGrpcTimerHandle
{
	uint64 Id = 0;
	bool IsValid() const { return Id != 0; }
};

// A serial execution context that call completions (promise fulfillment, stream delegates, deadline
// timers) run on. The game-thread context drains on FTSBackgroundableTicker; the nghttp2 backend
// supplies a transport-thread context.
class IGrpcExecutionContext : public TSharedFromThis<IGrpcExecutionContext, ESPMode::ThreadSafe>
{
public:
	virtual ~IGrpcExecutionContext() = default;

	// Callable from any thread. Runs Task on the context, FIFO relative to other posted tasks.
	virtual void Post(TUniqueFunction<void()> Task) = 0;

	// Runs Fn once on the context after DelaySeconds, an absolute deadline from the time of the call (a timer
	// added during a long tick is not aged by the part of the tick before it). Timers follow the wall clock, never
	// the ticker's DeltaTime (a fixed time step does not fire them early); only a test that enabled the game-thread
	// test clock (GrpcExecutionContextInternal.h) fast-forwards game-thread timers with synthetic tick deltas.
	virtual FGrpcTimerHandle AddTimer(double DelaySeconds, TUniqueFunction<void()> Fn) = 0;

	// Callable from any thread (both implementations are thread-safe). No-op for an invalid, fired or already
	// cancelled handle. Called on the context, the timer never fires afterwards; called off the context, a timer
	// the context already took to fire still runs (timer callbacks must tolerate that, e.g. by checking state).
	virtual void CancelTimer(FGrpcTimerHandle Handle) = 0;

	// True when the calling thread is the context's thread.
	virtual bool IsCurrent() const = 0;
};

// Process-wide game-thread context. Tasks and timers are drained in batches by one
// FTSBackgroundableTicker delegate, registered on first use and kept until shutdown.
GRPCCORE_API TSharedRef<IGrpcExecutionContext> GetGameThreadExecutionContext();

// Drain/Shutdown/Restart of the game-thread context are engine-internal (module lifetime and tests):
// see GrpcCore/GrpcExecutionContextInternal.h.
}
