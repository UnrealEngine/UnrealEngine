// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ByteTransport/IGrpcByteTransport.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace UE::Grpc::Nghttp2
{
class FGrpcTransportThread;

// Where the nghttp2 backend's periodic work (transport tick, connection pumps) and one-shot tasks run.
// GameThread host: FTSTicker::GetCoreTicker(). TransportThread host: the process-wide transport thread.
class IGrpcPumpHost
{
public:
	virtual ~IGrpcPumpHost() = default;

	// Registers a pump. Pumps run in registration order when the host runs them: every tick on the
	// game-thread host; on the transport thread in readiness mode a pump without readiness interest runs only on
	// an event, a wake or the 1 s safety net, not every pass. The pump receives the
	// host clock (see NowSeconds) and returns false to unregister itself. Safe to call from any thread
	// (a transport-thread host defers the registration to its thread when needed).
	virtual FDelegateHandle AddPump(TFunction<bool(double NowSeconds)> Pump) = 0;
	virtual void RemovePump(FDelegateHandle Handle) = 0;

	// Runs Task once on the host's thread (game thread: next core ticker tick).
	virtual void Post(TUniqueFunction<void()> Task) = 0;

	// Like Post, but moves out of Task only when it was accepted. Returns false when the host can no longer
	// run it (the transport thread stopped); Task is then left untouched. The game-thread host always accepts.
	virtual bool TryPost(TUniqueFunction<void()>& Task)
	{
		Post(MoveTemp(Task));
		return true;
	}

	virtual bool IsCurrent() const = 0;

	// The clock pumps are driven by. Consumers compute a delta as Now - Last, where Last starts at the
	// value of NowSeconds() read just before AddPump. The transport-thread host uses FPlatformTime::Seconds()
	// (or the test clock below while a test enabled it).
	// The game-thread host uses a clock that advances once per core ticker tick, by the real time since the
	// previous tick (a fixed time step, whose DeltaTime can outrun the wall clock, does not fire keepalive, connect
	// or idle timers early). While the game-thread test clock is enabled (EnableGameThreadTestClock in
	// GrpcCore/GrpcExecutionContextInternal.h) it advances by the tick's DeltaTime instead, so a test that ticks
	// FTSTicker with a synthetic delta fast-forwards pump time exactly.
	// Caveat: a pump added during a core-ticker tick after the host's clock ticker already ran sees a
	// first delta of 0 (not the full DeltaTime), so SecondsConnecting/keepalive/idle timers on a
	// reconnect start one frame later. Negligible.
	virtual double NowSeconds() const = 0;

	// Called from inside a pump that did work: a transport-thread host then polls at its short interval.
	virtual void MarkActive() {}

	// Readiness interest of a pump (Handle from AddPump on this host): what the transport thread waits for before
	// running it again (see FGrpcSocketInterest). Call on the host thread after each pump run and whenever the
	// pump's owner opens, blocks on or closes its socket (report an empty interest before or when closing).
	// Ignored off the host thread and by the game-thread host (the core ticker runs every pump each frame).
	virtual void SetPumpInterest(FDelegateHandle Handle, const FGrpcSocketInterest& Interest) {}

	// Any thread: run every pump soon (transport thread: wakes its wait). No-op on the game-thread host.
	virtual void Wake() {}

	// A callable for any thread with the effect of Wake() that never keeps the host's thread alive and is safe to
	// call after the host and its thread are gone (it then does nothing). Empty on the game-thread host. Byte
	// transports get it through IGrpcByteTransport::SetWakeCallback.
	virtual TFunction<void()> MakeWakeCallback() { return TFunction<void()>(); }
};

TSharedRef<IGrpcPumpHost> MakeGameThreadPumpHost();
TSharedRef<IGrpcPumpHost> MakeTransportThreadPumpHost(TSharedRef<FGrpcTransportThread, ESPMode::ThreadSafe> Thread);

// Test seam: the transport-thread counterpart of the game-thread host's virtual clock. While at least one
// caller has enabled it, every transport-thread host's NowSeconds() returns a virtual clock that advances only
// through AdvanceTransportThreadTestClock, so a test fast-forwards keepalive, idle and reconnect-backoff
// timers with synthetic deltas in both modes. Enable/disable nest (counted). The clock never goes backwards
// across enable/disable: it starts at the current host time, and after the last disable the host time keeps
// any lead the virtual clock had. Any thread. Not for production use.
void EnableTransportThreadTestClock();
void DisableTransportThreadTestClock();
void AdvanceTransportThreadTestClock(double DeltaSeconds);
}
