// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/IGrpcTransport.h"

namespace UE::Grpc::Nghttp2
{
// Resolves whether a transport should run in transport-thread mode.
//   1. Multithreading unsupported -> false (always falls back to game-thread mode).
//   2. -GrpcTransportThread=<0|1> on the command line wins over the console variable.
//   3. Console variable Grpc.TransportThread: 0 = false, 1 = true.
//   4. Console variable -1 (default): Policy == TransportThread. Where the platform has no socket readiness wait
//      (FGrpcTransportThread::bPlatformHasSocketWait false, no poll()/select()) the transport thread runs its
//      polling loop (Grpc.TransportThread.PollIntervalMs, 5 ms active by default there); there is no downgrade.
// The first resolution for each outcome is logged once per process (Log): the mode and why.
bool ShouldUseTransportThread(EGrpcThreadPolicy Policy);

// Why ResolveTransportThread chose its mode.
enum class ETransportThreadReason : uint8
{
	NoMultithreading,
	CommandLine,
	ConsoleVariable,
	Policy,
	PolicyPolling, // the policy asked for TransportThread on a platform without a readiness wait (polling loop)
};

// Clamps a polling interval in ms to [MinPollIntervalMs, MaxPollIntervalMs]; NaN gives the platform default.
double ClampPollIntervalMs(double Ms);
// Grpc.TransportThread.PollIntervalMs, clamped, in seconds: the polling loop's active interval.
double GetPollingActiveIntervalSeconds();

struct FTransportThreadDecision
{
	bool bUseTransportThread = false;
	ETransportThreadReason Reason = ETransportThreadReason::Policy;
};

// Test seam: the resolution above with explicit inputs (no global state, no logging).
FTransportThreadDecision ResolveTransportThread(EGrpcThreadPolicy Policy, const TCHAR* CommandLine,
	bool bSupportsMultithreading, int32 ConsoleVariableValue, bool bPlatformHasSocketWait);

// Test seam: same as ResolveTransportThread on a platform with the readiness wait.
bool ShouldUseTransportThread(EGrpcThreadPolicy Policy, const TCHAR* CommandLine, bool bSupportsMultithreading,
	int32 ConsoleVariableValue);

// Test seam: overrides FGrpcTransportThread::bPlatformHasSocketWait in ShouldUseTransportThread(Policy) (unset: the
// real value). Not thread safe; set from the game thread while no transport is being created.
void SetPlatformHasSocketWaitOverrideForTesting(TOptional<bool> bOverride);

// Whether a TransportThread-mode transport created on this thread would first-load the Sockets (and SSL when
// bNeedsSsl) module on the transport thread, which asserts. True when Create must fall back to GameThread mode.
bool WouldFirstLoadTransportModulesOffGameThread(bool bNeedsSsl);

// Test seam: simulates "created off the game thread" and/or "module loaded" without unloading real modules.
// Unset members use the real query. Not thread safe; set from the game thread while no Create is running.
struct FTransportModuleLoadOverride
{
	TOptional<bool> bOffGameThread;
	TOptional<bool> bSocketsLoaded;
	TOptional<bool> bSslLoaded;
};
void SetTransportModuleLoadOverride(const FTransportModuleLoadOverride& Override);
void ResetTransportModuleLoadOverride();
}
