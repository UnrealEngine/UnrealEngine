// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Queue.h"
#include "GrpcCore/GrpcExecutionContext.h"
#include "HAL/CriticalSection.h"
#include "HAL/Runnable.h"
#include "ByteTransport/IGrpcByteTransport.h"
#include "SocketSubsystem.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FEvent;
class FRunnableThread;
class FSocket;

namespace UE::Grpc::Nghttp2
{
class FGrpcWakeSocket;

// The single process-wide transport thread (named GrpcTransportThread). Each loop iteration: wait, drain
// commands (FIFO), run every pump, fire due timers.
//
// Wait (readiness mode, the default where the platform has BSD poll() or select() (bPlatformHasSocketWait) and
// ISocketSubsystem::IsSocketWaitSupported()): one
// ISocketSubsystem::QuerySocketStateMany call over a loopback UDP wake socket (FGrpcWakeSocket) plus the
// socket each pump reported through SetPumpInterest (Readable while the connection is open, Writable only
// while a connect is in progress or output is blocked; Error always). Post/AddTimer/Stop/Wake send one
// coalesced datagram to the wake socket; a Wake on the thread itself only flags the next wait. The timeout is
// 0 when any command is queued, any pump reported bReadyNow (TLS plaintext buffered in OpenSSL, unread
// in-memory bytes, completed DNS, deferred local work), a timer fired, a pump was added or removed, or the thread
// woke itself in the previous iteration; else the earliest of: the next timer deadline, every pump's
// WakeAfterSeconds deadline, the active interval while a pump called MarkActive(), and the safety net
// (ReadinessSafetyNetSeconds, 1 s). The safety net bounds the damage of a missed readiness event or a lost
// wake datagram: the loop then runs every pump at least once per second. An idle open stream therefore costs
// about one wakeup per second instead of continuous 1 ms polling.
//
// Wake socket recovery: the wake socket is polled for Readable and Error. A wait that could sleep and ended without
// the wake socket readable clears its pending flag (FGrpcWakeSocket::ClearStalePending), so a lost datagram delays
// at most the one notification it carried (by up to the safety net) and later notifications send again. Error on the
// wake socket, or readable with nothing to read, for MaxConsecutiveWakeErrors passes in a row recreates the wake
// socket (at most MaxWakeSocketReopens times in a row without a datagram received in between); after that, or when
// recreation fails, the thread switches to the polling loop for the rest of its life (one Warning per process). A
// wait that returns well before its timeout with no socket ready (a failed poll()/select()) also counts as an error.
//
// Wait (polling fallback: readiness unsupported on the platform (no poll()/select() at compile time, e.g. a console without them,
// or IsSocketWaitSupported() false), the wake socket could not be created, or SetForcePollingForTesting): wait on an FEvent with timeout min(next timer deadline, active interval). The
// active interval is 1 ms while the previous iteration saw activity (a command ran, a pump called
// MarkActive(), or a pump interest has bPollingActive, bReadyNow or bWantWrite), else 50 ms. The active interval is
// the console variable Grpc.TransportThread.PollIntervalMs (clamped to 1-50 ms; default DefaultPollIntervalMs: 5 ms
// where the platform has no poll()/select() (which resolves the TransportThread policy to this loop), else
// 1 ms). It does not affect the readiness wait. Post/AddTimer/Stop wake the loop at once through WakeEvent, and a
// timer deadline shortens the wait.
//
// Lifetime: Acquire() hands out shared references; releasing the last one stops and joins the thread.
// The last reference may be released on any thread, including the transport thread itself: the custom
// deleter installed by Acquire() then stops the thread and parks the object on a join list (no helper
// thread, no task graph), so Run() never touches freed memory. Parked objects whose loop has exited are
// joined and deleted by the next Acquire(), HasLiveInstanceForTesting(), or WaitForAllInstancesStopped()
// (module shutdown calls it); until then the exited OS thread stays unjoined.
//
// Stopping: after Stop() the loop finishes the current iteration, then runs a final drain of every
// command already queued (including commands those commands post), so work posted before the stop is
// never silently lost. From Stop() on, a command posted from another thread is dropped (logged, destroyed
// unrun), so producers that keep posting cannot keep a stopping thread alive; commands posted on the thread
// itself are accepted until the final drain is done, and dropped after it.
//
// Zombie phase: after the last strong reference is released on the transport thread, the object keeps
// running (rest of the iteration, final drain) with zero strong references. AsShared() is NOT valid
// then (and not valid after the last release in general). Use AsExecutionContext() (raw pointer plus a
// liveness flag, never AsShared()) or Post() on the raw pointer: both keep working until the thread is
// joined by the destructor (posts from other threads are dropped by then, see Stopping).
//
// Stop hooks: after the final drain (new commands are refused from then on) and before IsCurrent() turns
// false, the loop runs every registered stop hook on the thread. TransportThread-mode transports use one to
// shut their connections down, so every stream still open when the thread stops closes with Unavailable and
// its call completes (TransportThread completions inline, others through their context).
//
// Module shutdown: ShutdownForModule() refuses new threads (Acquire returns null, so new transports fall back
// to GameThread mode), stops the running thread, waits for its loop to exit and drains the game-thread
// completion queue.
class FGrpcTransportThread final : public FRunnable, public TSharedFromThis<FGrpcTransportThread, ESPMode::ThreadSafe>
{
public:
	// Lazily starts the thread. Returns null when multithreading is unavailable or thread creation fails.
	// A weak singleton guarded by a lock: a concurrent last-release and Acquire never hands out a
	// reference to a thread that is stopping (it starts a fresh one instead).
	static TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> Acquire();

	virtual ~FGrpcTransportThread() override;

	// Test-only: true while any instance exists (counted until its destructor finishes, i.e. after join).
	// Joins and deletes parked instances whose loop has exited first.
	static bool HasLiveInstanceForTesting();

	// Waits (polling) until no instance is alive, joining and deleting any instance whose last reference was
	// released on its own thread once its loop has exited. Returns false on timeout. Used by tests (an instance
	// lives until its last reference is released, so a transport still holding the thread keeps this waiting).
	// Not on a transport thread that is itself still alive (it would wait for itself).
	static bool WaitForAllInstancesStopped(double TimeoutSeconds);

	// Module shutdown, after ShutdownForModule: waits (polling) until the loop of every instance still alive has
	// exited (Run() returned), whether or not references to it remain (a TransportThread-mode transport that
	// outlives the module holds one). Joins and deletes parked instances whose loop has exited. Returns false on
	// timeout. Nothing runs module code on a transport thread afterwards, except the OS thread unwinding out of
	// Run(). Not on a transport thread.
	static bool WaitForAllLoopsFinished(double TimeoutSeconds);

	// Module shutdown (and its test seam). Game thread, never the transport thread. In order: refuse new
	// transport threads; stop the running one (its stop hooks close every live stream with Unavailable on
	// the thread); wait up to TimeoutSeconds for its loop to exit; then drain the game-thread completion queue
	// so the closes and connectivity changes the stop posted there are delivered before unload. Returns false
	// when the loop did not exit in time: the thread reference is then leaked rather than joined, and the drain is
	// skipped (one Warning) so game-thread delivery never overlaps a transport thread that is still running.
	static bool ShutdownForModule(double TimeoutSeconds);

	// Undo the refusal of new threads set by ShutdownForModule (StartupModule, and tests that use the seam).
	static void AllowNewThreads();

	// True once Run() returned (the loop, final drains and stop hooks are done; nothing more runs on the
	// thread). WaitForRunFinished must not be called on the transport thread.
	bool HasRunFinished() const { return bRunFinished; }
	bool WaitForRunFinished(double TimeoutSeconds) const;

	// Any thread. Hook runs once on the transport thread when the loop stops (see class comment). Removing
	// is a no-op after the hooks ran. Hooks run outside the lock: removing a hook from
	// a hook is a no-op, and a hook added after the stop started never runs.
	FDelegateHandle AddStopHook(TFunction<void()> Hook);
	void RemoveStopHook(FDelegateHandle Handle);

	uint32 GetThreadId() const { return ThreadId; }

	// Any thread. FIFO per producer, wakes the loop. Once stopping (see the class comment) the command is
	// dropped (destroyed unrun, on the caller's thread, after this returns its locks).
	void Post(TUniqueFunction<void()> Command);

	// Like Post, but moves out of Command only when it was accepted. On rejection (stopping, see the
	// class comment) Command is left untouched so the caller can destroy it outside its own locks.
	bool TryPost(TUniqueFunction<void()>& Command);

	// Transport thread only (call from a posted command). The pump returns false to be removed.
	FDelegateHandle AddPump(TFunction<bool(double NowSeconds)> Pump);
	void RemovePump(FDelegateHandle Handle);

	// Transport thread only, from inside a pump: report activity so the next wait uses the short interval.
	void MarkActive();

	// Transport thread only. Records what the pump (thread pump handle from AddPump) waits for before its next
	// run; replaces the previous interest. Pumps update it after each run and whenever they open, block on or
	// close their socket. A removed pump's interest is ignored. Unknown handles are ignored.
	void SetPumpInterest(FDelegateHandle Handle, const FGrpcSocketInterest& Interest);

	// Any thread: make the loop run an iteration (every pump) soon. Never keeps the thread alive; the caller
	// must hold a reference or otherwise know the object is alive (see MakeWakeFunction for a safe handle).
	void Wake();

	// A callable for any thread that wakes this thread while it is alive and does nothing afterwards (raw
	// pointer guarded by the liveness block, like AsExecutionContext). Never keeps the thread alive.
	TFunction<void()> MakeWakeFunction();

	// Wakes every live instance (test clock advances: pumps must observe the new time). Any thread.
	static void WakeAllInstances();

	// True when this instance waits on socket readiness (false: polling fallback, from the start or after the wake
	// socket failed for good). Any thread.
	bool UsesReadinessWait() const { return WakeSocket.IsValid() && !bWakeSocketFailed; }

	// Test seam: instances created while set use the polling fallback. Any thread; affects later Acquire calls.
	// An instance created while set is in the same state as one on a platform without the readiness wait (no wake
	// socket, polling loop), so tests of the forced fallback cover that platform path.
	static void SetForcePollingForTesting(bool bForce);

	// True when this platform's BSD socket layer has poll() or select(), i.e. FSocketSubsystemBSD::
	// QuerySocketStateMany is implemented. Decided at compile time: IsSocketWaitSupported() returns true on every
	// FSocketSubsystemBSD platform, including platforms without poll()/select(), where QuerySocketStateMany is a Fatal error (neither feature).
	// Without it the thread runs the polling loop (default there: 5 ms active, see DefaultPollIntervalMs).
	// Follow-up: a multi-socket wait (epoll based) would let such platforms use the readiness wait too.
	static constexpr bool bPlatformHasSocketWait = (PLATFORM_HAS_BSD_SOCKET_FEATURE_POLL || PLATFORM_HAS_BSD_SOCKET_FEATURE_SELECT);

	// The readiness decision after the test seam and the Sockets module checks: null when the readiness wait may be
	// used, else the reason for the polling fallback. Pure (no side effects); InitReadiness calls it with
	// bPlatformHasSocketWait and ISocketSubsystem::IsSocketWaitSupported(). Public for tests.
	static const TCHAR* GetReadinessUnavailableReason(bool bPlatformHasPollOrSelect, bool bSubsystemWaitSupported);

	// Test-only: loop iterations so far (each wait that returned and was followed by a pass).
	uint64 GetLoopIterationsForTesting() const { return LoopIterations.Load(); }
	// Test-only: the wake socket (null in polling mode). Its accessors document their threading.
	FGrpcWakeSocket* GetWakeSocketForTesting() const { return WakeSocket.Get(); }

	// Timers use FPlatformTime::Seconds(). Any thread may add; cancel is a no-op for a stale handle.
	// AddTimer after Stop() returns an invalid handle (the timer could never fire).
	FGrpcTimerHandle AddTimer(double DelaySeconds, TUniqueFunction<void()> Fn);
	void CancelTimer(FGrpcTimerHandle Handle);

	// Like AddTimer, but moves out of Fn only when the timer was created (valid handle).
	FGrpcTimerHandle TryAddTimer(double DelaySeconds, TUniqueFunction<void()>& Fn);

	// Removes a timer and returns its closure (null for a stale handle) so the caller can destroy it
	// outside its own locks.
	TUniqueFunction<void()> TakeTimer(FGrpcTimerHandle Handle);

	bool IsCurrent() const;

	// Post/AddTimer/CancelTimer/IsCurrent map to this thread. Holds the thread by raw pointer guarded by
	// a shared liveness block (bAlive true while the thread object is alive, cleared by the destructor
	// after the join and before anything is freed). Each context call holds the block's lock across the
	// check and the call into the thread, so the destructor cannot free the object in between. The lock
	// is never held while waiting for the transport thread. The context never keeps the thread alive,
	// works during the zombie phase, and once bAlive is cleared Post logs and drops, AddTimer returns an
	// invalid handle and IsCurrent is false (no thread id reuse confusion). IsCurrent is also false once
	// Run() has returned after an explicit Stop() with references still alive.
	// Rule: no user closure is ever destroyed while the lock is held (a rejected command or timer and a
	// cancelled timer are destroyed after the lock is released): a closure may hold the last thread
	// reference, and its destruction then joins the thread, which may itself be waiting on the lock.
	TSharedRef<IGrpcExecutionContext> AsExecutionContext();

	// FRunnable
	virtual bool Init() override { return true; }
	virtual uint32 Run() override;
	virtual void Stop() override;

	// Shared state block between the thread and its execution contexts.
	struct FLiveness
	{
		FCriticalSection Lock;
		bool bAlive = false;   // guarded by Lock
		bool bRunning = false; // guarded by Lock; cleared before the final drop pass
		TAtomic<bool> bDropWarned{false}; // one Warning per thread lifetime for dropped commands
	};

	// Logs a dropped command: Warning the first time for this thread, Verbose afterwards. Never call
	// with Alive->Lock held.
	static void LogDroppedCommand(FLiveness& Liveness);

	// Readiness mode: interval for pumps that cannot be waited on (see MaxPolledSockets) and for socketless retries.
	static constexpr double ActiveIntervalSeconds = 0.001;
	// Polling loop: active interval bounds and platform default in ms (console variable Grpc.TransportThread.PollIntervalMs).
	static constexpr double MinPollIntervalMs = 1.0;
	static constexpr double MaxPollIntervalMs = 50.0;
	static constexpr double DefaultPollIntervalMs = bPlatformHasSocketWait ? 1.0 : 5.0;
	static constexpr double IdleIntervalSeconds = 0.05;
	// Readiness mode: longest wait without any event (see the class comment).
	static constexpr double ReadinessSafetyNetSeconds = 1.0;
	// Readiness mode: most sockets in one wait (select() on Windows is limited to FD_SETSIZE == 64). Pumps beyond
	// it are served by the active interval instead (logged once).
	static constexpr int32 MaxPolledSockets = 64;
	// Readiness mode: consecutive passes with the wake socket in error before it is recreated, and recreations without
	// a successfully received wake datagram in between before the thread switches to the polling loop.
	static constexpr int32 MaxConsecutiveWakeErrors = 3;
	static constexpr int32 MaxWakeSocketReopens = 3;
	// Waits shorter than this (seconds) are not checked for an early return (timer resolution makes that unreliable).
	static constexpr double MinWaitForEarlyReturnCheck = 0.02;

private:
	FGrpcTransportThread(); // out of line: TUniquePtr<FGrpcWakeSocket> needs the complete type

	struct FPump
	{
		FDelegateHandle Handle;
		TFunction<bool(double)> Fn;
		bool bRemoved = false;
		FGrpcSocketInterest Interest;
		double WakeDeadline = -1.0; // FPlatformTime seconds; negative: none
	};

	struct FTimer
	{
		uint64 Id = 0;
		double Deadline = 0.0;
		TUniqueFunction<void()> Fn;
	};

	bool DrainCommands();
	void RunStopHooks();
	// Returns true when the pump list changed (a pump was added or removed).
	bool RunPumps(double Now);
	// Returns true when at least one timer fired.
	bool FireDueTimers(double Now);
	double ComputeWaitSeconds(double Now, bool bActive);
	// Readiness mode: builds the poll set, waits, drains the wake socket.
	void WaitForReadiness(bool bImmediate, bool bActive);
	// Readiness mode: the wake socket reported an error (or readable with nothing to read) in this pass.
	void HandleWakeSocketError();
	// Polling mode: whether any pump interest asks for the short interval.
	bool AnyPumpInterestActive() const;
	// Readiness setup at creation (under the singleton lock). Leaves WakeSocket null for the polling fallback.
	void InitReadiness();

	TQueue<TUniqueFunction<void()>, EQueueMode::Mpsc> Commands;
	FEvent* WakeEvent = nullptr;
	FRunnableThread* Thread = nullptr;
	TAtomic<uint32> ThreadId{0};
	TAtomic<bool> bStopRequested{false};
	TAtomic<bool> bFinalDrainDone{false};
	// Makes TryPost's stop check + enqueue atomic against Run() setting bFinalDrainDone. Never held while a command
	// runs or is destroyed.
	FCriticalSection PostMutex;
	TAtomic<bool> bRunFinished{false};
	// Shared with execution contexts; true from a successful start until after the join in the destructor.
	TSharedRef<FLiveness, ESPMode::ThreadSafe> Alive = MakeShared<FLiveness, ESPMode::ThreadSafe>();

	// Transport-thread only.
	TArray<TSharedPtr<FPump>> Pumps;
	bool bPumpActivity = false;
	bool bSelfWake = false; // Wake() on the thread during this iteration: next wait returns at once
	TArray<FSocket*> PollSockets; // reused per wait
	TArray<ISocketSubsystem::ESocketStateFlags> PollStates; // reused per wait

	// Readiness wait (null: polling fallback). Created before the thread starts. Its sockets are closed when Run()
	// ends (still inside the module lifetime: module shutdown waits for the loop), the object is deleted with the
	// thread; a Wake() after that is a no-op.
	ISocketSubsystem* SocketSubsystem = nullptr;
	TUniquePtr<FGrpcWakeSocket> WakeSocket;
	// Set on the transport thread when the wake socket failed for good: the loop and Wake() use the polling path from
	// then on (WakeSocket stays allocated until the destructor, so a racing Notify stays safe).
	TAtomic<bool> bWakeSocketFailed{false};
	int32 ConsecutiveWakeErrors = 0; // transport thread only
	int32 WakeSocketReopens = 0;     // transport thread only
	TAtomic<uint64> LoopIterations{0};

	FCriticalSection TimerMutex;
	TArray<FTimer> Timers;
	uint64 NextTimerId = 0;

	FCriticalSection StopHookMutex;
	TArray<TPair<FDelegateHandle, TFunction<void()>>> StopHooks; // guarded by StopHookMutex
};
}
