// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcExecutionContext.h"

// Engine-internal control of the game-thread execution context. Used by GrpcCore's and GrpcCoreNghttp2's
// module lifetime and by the gRPC test programs. Game code must not call these: shutting the context down
// turns every later completion into its dropped path.
namespace UE::Grpc
{
// Game thread only. Runs every task queued on the game-thread context now, plus the tasks they post (in
// rounds, bounded), without aging timers. Returns the number of tasks run. Module shutdown uses it to
// deliver completions a stopping transport posted (stream closes) before the module unloads. A task
// whose owner is already gone does nothing (completion tasks hold their owners weakly).
GRPCCORE_API int32 DrainGameThreadExecutionContext();

// Game thread only; called by GrpcCore's ShutdownModule. Drains the queue (as above), then refuses work:
// a later Post destroys its task at once on the calling thread (a dropped-task-aware task then completes
// its call there instead of breaking a promise at static teardown), AddTimer returns an invalid handle,
// pending timers are destroyed unfired and the ticker delegate is removed. Logs what it dropped.
GRPCCORE_API void ShutdownGameThreadExecutionContext();

// Accept work again after ShutdownGameThreadExecutionContext (GrpcCore's StartupModule, and tests).
GRPCCORE_API void RestartGameThreadExecutionContext();

// Test seam: game-thread virtual time. Off (production), game-thread context timers fire by their real
// (FPlatformTime) deadline only, and the nghttp2 GameThread pump host clock advances by real time, so a fixed
// time step (-benchmark, UseFixedTimeStep), whose DeltaTime can outrun the wall clock, never fires a deadline,
// keepalive, connect or idle timer early. While at least one caller has it enabled, timers also fire by the
// context clock and the GameThread pump host clock advances by the core ticker's DeltaTime, so a test that ticks
// with synthetic deltas fast-forwards them. Enable/disable nest (counted). Any thread. Not for production use.
GRPCCORE_API void EnableGameThreadTestClock();
GRPCCORE_API void DisableGameThreadTestClock();
GRPCCORE_API bool IsGameThreadTestClockEnabled();

// Enables the game-thread test clock for a scope.
class FScopedGameThreadTestClock
{
public:
	FScopedGameThreadTestClock() { EnableGameThreadTestClock(); }
	~FScopedGameThreadTestClock() { DisableGameThreadTestClock(); }
	UE_NONCOPYABLE(FScopedGameThreadTestClock);
};
}
