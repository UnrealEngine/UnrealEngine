// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Threading/GrpcTransportThread.h"

#include "GrpcCore/GrpcExecutionContextInternal.h"
#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Threading/GrpcTransportSettings.h"
#include "Threading/GrpcWakeSocket.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{
namespace
{
FCriticalSection GSingletonMutex;
TAtomic<int32> GLiveInstances{0};
bool GRefuseNewThreads = false; // guarded by GSingletonMutex; set by ShutdownForModule
// Instances whose last reference was released on their own thread, waiting to be joined and deleted by
// ReapFinishedThreads. Guarded by GSingletonMutex.
TArray<FGrpcTransportThread*> GPendingJoin;
// Every instance from construction until the end of its destructor (parked ones included), so module
// shutdown can wait for every loop to exit. Guarded by GSingletonMutex.
TArray<FGrpcTransportThread*> GAllInstances;
// SetForcePollingForTesting.
std::atomic<bool> GForcePollingForTesting{false};
// Set when FGrpcWakeSocket::Create failed for good (the platform cannot create the pair), or failed transiently in
// MaxWakeSocketTransientFailures consecutive instances: later instances (thread restarts) use the polling fallback at
// once instead of trying (and possibly blocking in the self-test) again under GSingletonMutex. A single transient
// failure (SE_ENOBUFS, a lost self-test datagram) does not latch: it would disable the readiness wait for the rest
// of the process.
std::atomic<bool> GWakeSocketCreateFailed{false};
// Consecutive instances whose wake socket creation failed transiently. Guarded by GSingletonMutex (InitReadiness).
int32 GWakeSocketTransientFailures = 0;
constexpr int32 MaxWakeSocketTransientFailures = 3;

// Deleter for the shared references. The last release can happen on the transport thread (a command,
// pump or timer closure holding the last strong ref); deleting there would join itself and free the
// object under Run(). Stop it and park it on the join list instead: no helper thread and no task graph
// (Async(EAsyncExecution::Thread) frees its own thread through a task that runs inline on that thread when
// the task graph has no workers, a self-join). The next Acquire or wait joins and deletes it.
// Lock order: GSingletonMutex is taken here on the transport thread, inside a command. Safe because no
// thread holding GSingletonMutex ever waits for a transport thread (Acquire only waits for the startup of
// a brand-new thread; ReapFinishedThreads deletes, i.e. joins, outside the lock).
void DeleteTransportThread(FGrpcTransportThread* Raw)
{
	if (Raw->IsCurrent())
	{
		Raw->Stop();
		FScopeLock Lock(&GSingletonMutex);
		GPendingJoin.Add(Raw);
	}
	else
	{
		delete Raw;
	}
}

// Joins and deletes every parked instance whose loop has exited. Never call with GSingletonMutex held: the
// delete joins the OS thread (it returns at once, the loop is done, but the thread may still be unwinding).
void ReapFinishedThreads()
{
	TArray<FGrpcTransportThread*> Finished;
	{
		FScopeLock Lock(&GSingletonMutex);
		for (int32 Index = GPendingJoin.Num() - 1; Index >= 0; --Index)
		{
			FGrpcTransportThread* Pending = GPendingJoin[Index];
			if (Pending->HasRunFinished() && !Pending->IsCurrent())
			{
				Finished.Add(Pending);
				GPendingJoin.RemoveAtSwap(Index);
			}
		}
	}
	for (FGrpcTransportThread* Pending : Finished)
	{
		delete Pending;
	}
}
TWeakPtr<FGrpcTransportThread, ESPMode::ThreadSafe> GSingleton;

class FTransportThreadContext final : public IGrpcExecutionContext
{
public:
	FTransportThreadContext(FGrpcTransportThread* InThread, TSharedRef<FGrpcTransportThread::FLiveness, ESPMode::ThreadSafe> InAlive, uint32 InThreadId)
		: Thread(InThread)
		, Alive(MoveTemp(InAlive))
		, ThreadId(InThreadId)
	{
	}

	// No user closure is destroyed while Alive->Lock is held: a closure may hold the last thread
	// reference, and destroying it then deletes and joins the thread on this thread while the transport
	// thread may be blocked on the same lock. Rejected or removed closures are destroyed after the scope.
	virtual void Post(TUniqueFunction<void()> Task) override
	{
		bool bAccepted = false;
		{
			FScopeLock Lock(&Alive->Lock);
			if (Alive->bAlive)
			{
				bAccepted = Thread->TryPost(Task);
			}
		}
		if (!bAccepted)
		{
			Task = nullptr; // outside the lock
			FGrpcTransportThread::LogDroppedCommand(*Alive);
		}
	}

	virtual FGrpcTimerHandle AddTimer(double DelaySeconds, TUniqueFunction<void()> Fn) override
	{
		FGrpcTimerHandle Handle;
		{
			FScopeLock Lock(&Alive->Lock);
			if (Alive->bAlive)
			{
				Handle = Thread->TryAddTimer(DelaySeconds, Fn);
			}
		}
		Fn = nullptr; // a rejected closure is destroyed outside the lock
		return Handle;
	}

	virtual void CancelTimer(FGrpcTimerHandle Handle) override
	{
		TUniqueFunction<void()> Removed;
		{
			FScopeLock Lock(&Alive->Lock);
			if (Alive->bAlive)
			{
				Removed = Thread->TakeTimer(Handle);
			}
		}
		Removed = nullptr; // outside the lock: may be the last thread reference (delete + join here)
	}

	virtual bool IsCurrent() const override
	{
		// The liveness checks guard against the OS reusing the id after the thread exited.
		FScopeLock Lock(&Alive->Lock);
		return Alive->bAlive && Alive->bRunning && FPlatformTLS::GetCurrentThreadId() == ThreadId;
	}

private:
	FGrpcTransportThread* Thread;
	TSharedRef<FGrpcTransportThread::FLiveness, ESPMode::ThreadSafe> Alive;
	uint32 ThreadId;
};
}

TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> FGrpcTransportThread::Acquire()
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return nullptr;
	}

	ReapFinishedThreads();

	// Declared before the lock so a stale (stopping) instance is released after the mutex is dropped:
	// releasing it may join the thread.
	TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> Stale;
	FScopeLock Lock(&GSingletonMutex);
	if (GRefuseNewThreads)
	{
		// After module shutdown: the caller falls back to GameThread mode.
		UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport thread requested after module shutdown; using GameThread mode");
		return nullptr;
	}
	if (TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> Existing = GSingleton.Pin())
	{
		if (!Existing->bStopRequested)
		{
			return Existing;
		}
		Stale = MoveTemp(Existing);
	}

	++GLiveInstances;
	TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> Created = MakeShareable(new FGrpcTransportThread(), &DeleteTransportThread);
	GAllInstances.Add(Created.Get());
	Created->WakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
	Created->InitReadiness(); // before the thread starts: Run() picks the wait from WakeSocket
	Created->Thread = FRunnableThread::Create(Created.Get(), TEXT("GrpcTransportThread"), 128 * 1024, TPri_Normal);
	if (!Created->Thread)
	{
		UE_LOGF(LogGrpcNghttp2, Error, "Failed to create the gRPC transport thread");
		return nullptr;
	}
	Created->ThreadId = Created->Thread->GetThreadID();
	{
		FScopeLock AliveLock(&Created->Alive->Lock);
		Created->Alive->bAlive = true;
		Created->Alive->bRunning = true;
	}
	GSingleton = Created;
	return Created;
}

FGrpcTransportThread::FGrpcTransportThread() = default;

const TCHAR* FGrpcTransportThread::GetReadinessUnavailableReason(bool bPlatformHasPollOrSelect, bool bSubsystemWaitSupported)
{
	// The compile-time check comes first: IsSocketWaitSupported() is true on platforms without poll()/select(), but its QuerySocketStateMany is a
	// Fatal error (no poll() or select()). Follow-up: an epoll-based multi-socket wait for such platforms.
	if (!bPlatformHasPollOrSelect)
	{
		return TEXT("this platform has no BSD poll() or select() (QuerySocketStateMany is not implemented)");
	}
	if (!bSubsystemWaitSupported)
	{
		return TEXT("socket readiness wait (QuerySocketStateMany) is not supported on this platform");
	}
	return nullptr;
}

void FGrpcTransportThread::InitReadiness()
{
	// Logged once per process (Log, or Warning when the platform supports the wait but setup failed).
	auto Fallback = [](const TCHAR* Reason, bool bUnexpected)
	{
		static std::atomic<bool> bLogged{false};
		if (!bLogged.exchange(true))
		{
			if (bUnexpected)
			{
				UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport thread uses the polling fallback: %ls", Reason);
			}
			else
			{
				UE_LOGF(LogGrpcNghttp2, Log, "gRPC transport thread uses the polling fallback: %ls", Reason);
			}
		}
		else
		{
			UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport thread uses the polling fallback: %ls", Reason);
		}
	};
	if (GForcePollingForTesting.load())
	{
		UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport thread uses the polling fallback: forced by a test");
		return;
	}
	// No socket subsystem access at all on a platform without poll()/select(): the readiness wait, the wake socket
	// self-test (FSocket::Wait) and QuerySocketStateMany are never reached there.
	if (const TCHAR* Reason = GetReadinessUnavailableReason(bPlatformHasSocketWait, true))
	{
		Fallback(Reason, false);
		return;
	}
	// ISocketSubsystem::Get may load the Sockets module, which only the game thread may do. Defense only: the module's
	// StartupModule loads Sockets, so this is reachable only when the module was not started through the module
	// manager.
	if (!IsInGameThread() && FModuleManager::Get().GetModule(TEXT("Sockets")) == nullptr)
	{
		Fallback(TEXT("the Sockets module is not loaded (thread started off the game thread)"), false);
		return;
	}
	ISocketSubsystem* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (Subsystem == nullptr)
	{
		Fallback(TEXT("no platform socket subsystem"), false);
		return;
	}
	if (const TCHAR* Reason = GetReadinessUnavailableReason(bPlatformHasSocketWait, Subsystem->IsSocketWaitSupported()))
	{
		Fallback(Reason, false);
		return;
	}
	if (GWakeSocketCreateFailed.load())
	{
		Fallback(TEXT("the loopback wake socket could not be created (earlier in this process)"), true);
		return;
	}
	FString CreateFailure;
	bool bTransientFailure = false;
	WakeSocket = FGrpcWakeSocket::Create(*Subsystem, &CreateFailure, &bTransientFailure);
	if (!WakeSocket.IsValid())
	{
		if (!bTransientFailure || ++GWakeSocketTransientFailures >= MaxWakeSocketTransientFailures)
		{
			GWakeSocketCreateFailed.store(true);
		}
		Fallback(*FString::Printf(TEXT("the loopback wake socket could not be created: %s"), *CreateFailure), true);
		return;
	}
	GWakeSocketTransientFailures = 0;
	SocketSubsystem = Subsystem;
}

FGrpcTransportThread::~FGrpcTransportThread()
{
	Stop();
	if (Thread)
	{
		check(!IsCurrent()); // the deleter parks the instance when the last release is on the transport thread
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}
	{
		// Only after the join (never hold this lock while joining): contexts keep working through the
		// zombie phase. Taking the lock waits out any context call still inside the thread object.
		FScopeLock AliveLock(&Alive->Lock);
		Alive->bAlive = false;
		Alive->bRunning = false;
	}

	// Anything enqueued after the final drain (a Post racing the shutdown) is dropped.
	int32 Dropped = 0;
	TUniqueFunction<void()> Dead;
	while (Commands.Dequeue(Dead))
	{
		Dead = nullptr;
		++Dropped;
	}
	if (Dropped > 0)
	{
		// Shares the one-Warning-per-lifetime budget with LogDroppedCommand.
		if (!Alive->bDropWarned.Exchange(true))
		{
			UE_LOGF(LogGrpcNghttp2, Warning, "Dropped %d gRPC transport command(s) posted while the thread was stopping", Dropped);
		}
		else
		{
			UE_LOGF(LogGrpcNghttp2, Verbose, "Dropped %d gRPC transport command(s) posted while the thread was stopping", Dropped);
		}
	}

	if (WakeEvent)
	{
		FPlatformProcess::ReturnSynchEventToPool(WakeEvent);
		WakeEvent = nullptr;
	}
	// Its sockets were closed when Run() ended (or are closed here when the thread never ran).
	WakeSocket.Reset();
	{
		// Recursive: the Acquire failure path destroys the instance under this lock. No holder of the lock
		// waits for a transport thread, and the join above is already done.
		FScopeLock Lock(&GSingletonMutex);
		GAllInstances.RemoveSingleSwap(this);
	}
	--GLiveInstances;
}

bool FGrpcTransportThread::HasLiveInstanceForTesting()
{
	ReapFinishedThreads();
	return GLiveInstances.Load() > 0;
}

bool FGrpcTransportThread::WaitForAllInstancesStopped(double TimeoutSeconds)
{
	const double End = FPlatformTime::Seconds() + TimeoutSeconds;
	for (;;)
	{
		ReapFinishedThreads();
		if (GLiveInstances.Load() <= 0)
		{
			break;
		}
		if (FPlatformTime::Seconds() >= End)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.005f);
	}
	return true;
}

bool FGrpcTransportThread::WaitForAllLoopsFinished(double TimeoutSeconds)
{
	const double End = FPlatformTime::Seconds() + TimeoutSeconds;
	for (;;)
	{
		ReapFinishedThreads();
		bool bAllFinished = true;
		{
			// Instances are removed under this lock at the end of their destructor, so each pointer is valid here.
			// An instance whose thread failed to start is added and destroyed inside one Acquire lock scope, so
			// every instance seen here has a started thread.
			FScopeLock Lock(&GSingletonMutex);
			for (const FGrpcTransportThread* Instance : GAllInstances)
			{
				if (!Instance->HasRunFinished())
				{
					bAllFinished = false;
					break;
				}
			}
		}
		if (bAllFinished)
		{
			return true;
		}
		if (FPlatformTime::Seconds() >= End)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.005f);
	}
}

bool FGrpcTransportThread::ShutdownForModule(double TimeoutSeconds)
{
	TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe> Running;
	{
		FScopeLock Lock(&GSingletonMutex);
		GRefuseNewThreads = true;
		Running = GSingleton.Pin();
	}
	bool bStopped = true;
	if (Running.IsValid())
	{
		check(!Running->IsCurrent());
		// Commands already queued still run (final drain); later ones are refused (their dropped paths close
		// their streams). Then the stop hooks close every stream still open with Unavailable.
		Running->Stop();
		bStopped = Running->WaitForRunFinished(TimeoutSeconds);
		if (!bStopped)
		{
			// Releasing could make this thread join a thread that does not exit: leak the reference instead.
			// The loop may still be running and posting to the game-thread context: draining now could run
			// game-thread delivery concurrently with it, so the drain is left to the GrpcCore module shutdown.
			UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport thread loop did not exit within %.1f s at shutdown; leaking it and skipping the game-thread completion drain", TimeoutSeconds);
			new TSharedPtr<FGrpcTransportThread, ESPMode::ThreadSafe>(MoveTemp(Running));
			return false;
		}
		Running.Reset(); // the loop has exited: a last-reference release joins at once
	}

	// The stop posted stream closes (game-thread completions) and connectivity changes to the game-thread
	// context: deliver them now, before the module can unload.
	const int32 Delivered = DrainGameThreadExecutionContext();
	UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport shutdown delivered %d queued game-thread completion task(s)", Delivered);
	return true;
}

void FGrpcTransportThread::AllowNewThreads()
{
	FScopeLock Lock(&GSingletonMutex);
	GRefuseNewThreads = false;
}

bool FGrpcTransportThread::WaitForRunFinished(double TimeoutSeconds) const
{
	check(!IsCurrent());
	const double End = FPlatformTime::Seconds() + TimeoutSeconds;
	while (!bRunFinished)
	{
		if (FPlatformTime::Seconds() >= End)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.001f);
	}
	return true;
}

FDelegateHandle FGrpcTransportThread::AddStopHook(TFunction<void()> Hook)
{
	FDelegateHandle Handle(FDelegateHandle::GenerateNewHandle);
	FScopeLock Lock(&StopHookMutex);
	StopHooks.Emplace(Handle, MoveTemp(Hook));
	return Handle;
}

void FGrpcTransportThread::RemoveStopHook(FDelegateHandle Handle)
{
	TFunction<void()> Removed;
	{
		FScopeLock Lock(&StopHookMutex);
		const int32 Index = StopHooks.IndexOfByPredicate([&Handle](const TPair<FDelegateHandle, TFunction<void()>>& Entry) { return Entry.Key == Handle; });
		if (Index != INDEX_NONE)
		{
			Removed = MoveTemp(StopHooks[Index].Value);
			StopHooks.RemoveAt(Index);
		}
	}
	// Removed is destroyed here, outside the lock.
}

void FGrpcTransportThread::RunStopHooks()
{
	// Run outside the lock: a hook runs user completions inline, which may release a transport (whose
	// destructor removes its hook) or start new calls.
	TArray<TPair<FDelegateHandle, TFunction<void()>>> Hooks;
	{
		FScopeLock Lock(&StopHookMutex);
		Hooks = MoveTemp(StopHooks);
		StopHooks.Reset();
	}
	for (TPair<FDelegateHandle, TFunction<void()>>& Entry : Hooks)
	{
		Entry.Value();
	}
}

void FGrpcTransportThread::LogDroppedCommand(FLiveness& Liveness)
{
	if (!Liveness.bDropWarned.Exchange(true))
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "Dropping a gRPC transport command posted after the transport thread stopped (further drops for this thread log at Verbose)");
	}
	else
	{
		UE_LOGF(LogGrpcNghttp2, Verbose, "Dropping a gRPC transport command posted after the transport thread stopped");
	}
}

void FGrpcTransportThread::Post(TUniqueFunction<void()> Command)
{
	if (!TryPost(Command))
	{
		// Command may hold the last reference: destroying it can delete this object (inline, on this
		// thread). Copy what the log needs first and touch no member after the destroy.
		TSharedRef<FLiveness, ESPMode::ThreadSafe> LocalAlive = Alive;
		Command = nullptr;
		LogDroppedCommand(*LocalAlive);
	}
}

bool FGrpcTransportThread::TryPost(TUniqueFunction<void()>& Command)
{
	// Once stopping, only the thread itself may still add work (commands the final drain runs post more). Accepting
	// posts from other threads until the final drain is done would let producers that keep posting keep the thread
	// alive: every drain runs until the queue is empty. A post accepted before the stop is still run by the final
	// drain. PostMutex makes the check and the enqueue one step against Run() setting bFinalDrainDone: a command is
	// either enqueued before the last drain (so it runs) or refused here, never accepted and then dropped.
	{
		FScopeLock Lock(&PostMutex);
		if (bFinalDrainDone || (bStopRequested && !IsCurrent()))
		{
			return false;
		}
		Commands.Enqueue(MoveTemp(Command));
	}
	// After the enqueue: the loop re-checks the queue after draining the wake socket. On the loop thread itself in
	// readiness mode no wake is needed: the next WaitForReadiness sees the non-empty queue and does not sleep.
	if (!(UsesReadinessWait() && IsCurrent()))
	{
		Wake();
	}
	return true;
}

FDelegateHandle FGrpcTransportThread::AddPump(TFunction<bool(double NowSeconds)> Pump)
{
	check(IsCurrent());
	TSharedPtr<FPump> Entry = MakeShared<FPump>();
	Entry->Handle = FDelegateHandle(FDelegateHandle::GenerateNewHandle);
	Entry->Fn = MoveTemp(Pump);
	Pumps.Add(Entry);
	return Entry->Handle;
}

void FGrpcTransportThread::RemovePump(FDelegateHandle Handle)
{
	check(IsCurrent());
	for (const TSharedPtr<FPump>& Entry : Pumps)
	{
		if (Entry->Handle == Handle)
		{
			Entry->bRemoved = true; // compacted by the loop; safe if called from inside a pump
		}
	}
}

void FGrpcTransportThread::MarkActive()
{
	check(IsCurrent());
	bPumpActivity = true;
}

void FGrpcTransportThread::SetPumpInterest(FDelegateHandle Handle, const FGrpcSocketInterest& Interest)
{
	check(IsCurrent());
	for (const TSharedPtr<FPump>& Entry : Pumps)
	{
		if (Entry->Handle == Handle)
		{
			Entry->Interest = Interest;
			Entry->WakeDeadline = Interest.WakeAfterSeconds >= 0.0 ? FPlatformTime::Seconds() + Interest.WakeAfterSeconds : -1.0;
			return;
		}
	}
}

void FGrpcTransportThread::Wake()
{
	if (UsesReadinessWait())
	{
		if (IsCurrent())
		{
			bSelfWake = true; // the loop is running right now: just skip the next sleep
		}
		else
		{
			WakeSocket->Notify();
		}
	}
	else if (WakeEvent)
	{
		WakeEvent->Trigger();
	}
}

TFunction<void()> FGrpcTransportThread::MakeWakeFunction()
{
	TSharedRef<FLiveness, ESPMode::ThreadSafe> LocalAlive = Alive;
	FGrpcTransportThread* Raw = this;
	return [LocalAlive, Raw]()
	{
		// The destructor clears bAlive under this lock after the join and before freeing anything.
		FScopeLock Lock(&LocalAlive->Lock);
		if (LocalAlive->bAlive)
		{
			Raw->Wake();
		}
	};
}

void FGrpcTransportThread::WakeAllInstances()
{
	// Instances leave GAllInstances under GSingletonMutex at the end of their destructor, so each pointer is valid
	// here; bAlive (cleared before the wake socket and event are freed) guards the wake itself. Lock order
	// GSingletonMutex -> Alive->Lock, as in Acquire.
	FScopeLock Lock(&GSingletonMutex);
	for (FGrpcTransportThread* Instance : GAllInstances)
	{
		FScopeLock AliveLock(&Instance->Alive->Lock);
		if (Instance->Alive->bAlive)
		{
			Instance->Wake();
		}
	}
}

void FGrpcTransportThread::SetForcePollingForTesting(bool bForce)
{
	GForcePollingForTesting.store(bForce);
}

FGrpcTimerHandle FGrpcTransportThread::AddTimer(double DelaySeconds, TUniqueFunction<void()> Fn)
{
	return TryAddTimer(DelaySeconds, Fn); // a rejected Fn is destroyed when this returns (no lock held)
}

FGrpcTimerHandle FGrpcTransportThread::TryAddTimer(double DelaySeconds, TUniqueFunction<void()>& Fn)
{
	FGrpcTimerHandle Handle;
	if (bStopRequested)
	{
		return Handle; // the loop is exiting; the timer could never fire
	}
	{
		FScopeLock Lock(&TimerMutex);
		Handle.Id = ++NextTimerId;
		FTimer& Timer = Timers.AddDefaulted_GetRef();
		Timer.Id = Handle.Id;
		Timer.Deadline = FPlatformTime::Seconds() + FMath::Max(0.0, DelaySeconds);
		Timer.Fn = MoveTemp(Fn);
	}
	// The new deadline may be earlier than the current wait. On the loop thread in readiness mode the next
	// WaitForReadiness recomputes the wait from the timer list, so no wake is needed.
	if (!(UsesReadinessWait() && IsCurrent()))
	{
		Wake();
	}
	return Handle;
}

void FGrpcTransportThread::CancelTimer(FGrpcTimerHandle Handle)
{
	TUniqueFunction<void()> Dead = TakeTimer(Handle); // destroyed here, outside the timer lock
}

TUniqueFunction<void()> FGrpcTransportThread::TakeTimer(FGrpcTimerHandle Handle)
{
	TUniqueFunction<void()> Taken;
	if (!Handle.IsValid())
	{
		return Taken;
	}
	FScopeLock Lock(&TimerMutex);
	const int32 Index = Timers.IndexOfByPredicate([&Handle](const FTimer& T) { return T.Id == Handle.Id; });
	if (Index != INDEX_NONE)
	{
		Taken = MoveTemp(Timers[Index].Fn);
		Timers.RemoveAt(Index);
	}
	return Taken;
}

bool FGrpcTransportThread::IsCurrent() const
{
	return FPlatformTLS::GetCurrentThreadId() == ThreadId;
}

TSharedRef<IGrpcExecutionContext> FGrpcTransportThread::AsExecutionContext()
{
	// Never AsShared(): this can run in the zombie phase with zero strong references.
	return MakeShared<FTransportThreadContext, ESPMode::ThreadSafe>(this, Alive, ThreadId);
}

void FGrpcTransportThread::Stop()
{
	bStopRequested = true;
	Wake();
}

bool FGrpcTransportThread::DrainCommands()
{
	bool bRan = false;
	TUniqueFunction<void()> Command;
	while (Commands.Dequeue(Command))
	{
		Command();
		Command = nullptr;
		bRan = true;
	}
	return bRan;
}

bool FGrpcTransportThread::RunPumps(double Now)
{
	const int32 NumBefore = Pumps.Num();
	// Index loop over shared entries: a pump may add or remove pumps (including itself).
	for (int32 Index = 0; Index < Pumps.Num(); ++Index)
	{
		TSharedPtr<FPump> Entry = Pumps[Index];
		if (!Entry->bRemoved && !Entry->Fn(Now))
		{
			Entry->bRemoved = true;
		}
	}
	const int32 NumRemoved = Pumps.RemoveAll([](const TSharedPtr<FPump>& Entry) { return Entry->bRemoved; });
	return NumRemoved > 0 || Pumps.Num() != NumBefore;
}

bool FGrpcTransportThread::FireDueTimers(double Now)
{
	bool bFired = false;
	// One at a time, earliest deadline first, so a callback can cancel a sibling that is also due.
	for (;;)
	{
		TUniqueFunction<void()> Fn;
		{
			FScopeLock Lock(&TimerMutex);
			int32 Best = INDEX_NONE;
			for (int32 Index = 0; Index < Timers.Num(); ++Index)
			{
				if (Timers[Index].Deadline <= Now && (Best == INDEX_NONE || Timers[Index].Deadline < Timers[Best].Deadline))
				{
					Best = Index;
				}
			}
			if (Best == INDEX_NONE)
			{
				return bFired;
			}
			Fn = MoveTemp(Timers[Best].Fn);
			Timers.RemoveAt(Best);
		}
		Fn();
		bFired = true;
	}
}

double FGrpcTransportThread::ComputeWaitSeconds(double Now, bool bActive)
{
	double Wait = bActive ? GetPollingActiveIntervalSeconds() : IdleIntervalSeconds;
	FScopeLock Lock(&TimerMutex);
	for (const FTimer& Timer : Timers)
	{
		Wait = FMath::Min(Wait, Timer.Deadline - Now);
	}
	return FMath::Max(0.0, Wait);
}

bool FGrpcTransportThread::AnyPumpInterestActive() const
{
	for (const TSharedPtr<FPump>& Entry : Pumps)
	{
		const FGrpcSocketInterest& Interest = Entry->Interest;
		if (!Entry->bRemoved && (Interest.bPollingActive || Interest.bReadyNow || Interest.bWantWrite))
		{
			return true;
		}
	}
	return false;
}

void FGrpcTransportThread::WaitForReadiness(bool bImmediate, bool bActive)
{
	using EFlags = ISocketSubsystem::ESocketStateFlags;
	// Only reached with a wake socket, which InitReadiness never creates without poll()/select().
	checkSlow(bPlatformHasSocketWait);
	const double Now = FPlatformTime::Seconds();
	double Wait = bActive ? ActiveIntervalSeconds : ReadinessSafetyNetSeconds;
	// Commands enqueued since the last drain (their wake datagram may already have been drained) run now.
	bool bReadyNow = bImmediate || !Commands.IsEmpty();

	PollSockets.Reset();
	PollStates.Reset();
	PollSockets.Add(WakeSocket->GetSocket());
	PollStates.Add((EFlags)((uint8)EFlags::Readable | (uint8)EFlags::Error));
	bool bOverflow = false;
	for (const TSharedPtr<FPump>& Entry : Pumps)
	{
		if (Entry->bRemoved)
		{
			continue; // its owner may already have closed the socket
		}
		const FGrpcSocketInterest& Interest = Entry->Interest;
		bReadyNow |= Interest.bReadyNow;
		if (Entry->WakeDeadline >= 0.0)
		{
			Wait = FMath::Min(Wait, Entry->WakeDeadline - Now);
		}
		if (Interest.Socket != nullptr && (Interest.bWantRead || Interest.bWantWrite))
		{
			if (PollSockets.Num() >= MaxPolledSockets)
			{
				bOverflow = true;
				continue;
			}
			uint8 Bits = (uint8)EFlags::Error;
			Bits |= Interest.bWantRead ? (uint8)EFlags::Readable : 0;
			Bits |= Interest.bWantWrite ? (uint8)EFlags::Writable : 0;
			PollSockets.Add(Interest.Socket);
			PollStates.Add((EFlags)Bits);
		}
	}
	if (bOverflow)
	{
		// Sockets past the select() limit are served by short polling instead.
		Wait = FMath::Min(Wait, ActiveIntervalSeconds);
		static std::atomic<bool> bOverflowLogged{false};
		if (!bOverflowLogged.exchange(true))
		{
			UE_LOGF(LogGrpcNghttp2, Log, "gRPC transport thread has more than %d sockets to wait on; the rest are polled every %.0f ms", MaxPolledSockets, ActiveIntervalSeconds * 1000.0);
		}
	}
	{
		FScopeLock Lock(&TimerMutex);
		for (const FTimer& Timer : Timers)
		{
			Wait = FMath::Min(Wait, Timer.Deadline - Now);
		}
	}
	if (bReadyNow)
	{
		Wait = 0.0;
	}
	// Test seam: a wake socket in error makes poll() return at once with Error on it.
	const bool bSimulatedError = WakeSocket->GetSimulatedErrorForTesting() != FGrpcWakeSocket::ESimulatedError::None;
	if (bSimulatedError)
	{
		Wait = 0.0;
	}
	// poll() takes whole milliseconds: round up so a sub-millisecond remainder does not spin.
	Wait = Wait > 0.0 ? FMath::CeilToDouble(Wait * 1000.0) / 1000.0 : 0.0;

	const double WaitStart = FPlatformTime::Seconds();
	SocketSubsystem->QuerySocketStateMany(PollSockets, PollStates, FTimespan::FromSeconds(Wait));
	const uint8 WakeState = (uint8)PollStates[0] | (bSimulatedError ? (uint8)EFlags::Error : 0);
	bool bWakeError = (WakeState & (uint8)EFlags::Error) != 0;
	if (!bWakeError && Wait >= MinWaitForEarlyReturnCheck)
	{
		// A failed poll()/select() (e.g. a socket the platform invalidated) reports nothing and returns at once; that
		// would spin too. A wait that ends well before its timeout with no socket ready counts as a wake socket error
		// (an occasional EINTR stays below MaxConsecutiveWakeErrors). Only long waits are tested: a short wait (timer
		// heavy loops) can expire early by the timer resolution (about 1-16 ms on Windows) with nothing ready, and
		// that must not look like an error and reopen the wake socket. The safety net wait is long, so a broken
		// socket is still caught within a few passes.
		bool bAnyState = false;
		for (const EFlags State : PollStates)
		{
			bAnyState |= (uint8)State != 0;
		}
		bWakeError = !bAnyState && FPlatformTime::Seconds() - WaitStart < Wait * 0.5;
	}
	if (!bWakeError && (WakeState & (uint8)EFlags::Readable) != 0)
	{
		// Readable with nothing to read: a broken socket that would make every wait return at once.
		bWakeError = WakeSocket->Drain() <= 0;
		if (!bWakeError)
		{
			WakeSocketReopens = 0; // the wake socket works: a later error streak gets the full recreation budget
		}
	}
	else if (!bWakeError && Wait > 0.0)
	{
		// The wait could sleep and ended (timeout or another socket) with no wake datagram: a pending flag now belongs
		// to a datagram that was lost. Clear it so the next Notify sends again. No wake is lost: the loop drains the
		// command queue and recomputes timers and interests right after this returns.
		WakeSocket->ClearStalePending();
	}
	if (bWakeError)
	{
		HandleWakeSocketError();
	}
	else
	{
		ConsecutiveWakeErrors = 0;
	}
}

void FGrpcTransportThread::HandleWakeSocketError()
{
	if (++ConsecutiveWakeErrors < MaxConsecutiveWakeErrors)
	{
		return; // a single spurious report (e.g. readable then EAGAIN) is not a broken socket
	}
	ConsecutiveWakeErrors = 0;
	if (WakeSocketReopens < MaxWakeSocketReopens && WakeSocket->Reopen())
	{
		++WakeSocketReopens;
		static std::atomic<bool> bReopenLogged{false};
		if (!bReopenLogged.exchange(true))
		{
			UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport wake socket reported errors; recreated it (further recreations log at Verbose)");
		}
		else
		{
			UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport wake socket reported errors; recreated it (%d)", WakeSocketReopens);
		}
		return;
	}
	// Give up on the readiness wait for this thread: from here on Wake() triggers the event and the loop polls.
	// Notifications that went to the wake socket just before this are picked up by the polling interval (50 ms).
	bWakeSocketFailed = true;
	static std::atomic<bool> bFailLogged{false};
	if (!bFailLogged.exchange(true))
	{
		UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport wake socket keeps failing after %d recreation(s); the transport thread switches to the polling loop", WakeSocketReopens);
	}
	else
	{
		UE_LOGF(LogGrpcNghttp2, Verbose, "gRPC transport wake socket keeps failing after %d recreation(s); the transport thread switches to the polling loop", WakeSocketReopens);
	}
}

uint32 FGrpcTransportThread::Run()
{
	ThreadId = FPlatformTLS::GetCurrentThreadId();
	bool bActive = false;
	bool bImmediate = false;
	while (!bStopRequested)
	{
		// Per pass: the thread switches to the polling loop if its wake socket fails for good.
		const bool bReadiness = UsesReadinessWait();
		if (bReadiness)
		{
			WaitForReadiness(bImmediate, bActive);
		}
		else
		{
			WakeEvent->Wait(FTimespan::FromSeconds(ComputeWaitSeconds(FPlatformTime::Seconds(), bActive)));
		}
		if (bStopRequested)
		{
			break;
		}

		++LoopIterations;
		bPumpActivity = false;
		bSelfWake = false;
		const bool bRanCommands = DrainCommands();
		const bool bPumpsChanged = RunPumps(FPlatformTime::Seconds());
		const bool bTimersFired = FireDueTimers(FPlatformTime::Seconds());
		if (bReadiness)
		{
			// Pumps already ran after the commands, so their interests are current. Run again at once when the pump
			// set changed (a removed connection pump: the transport pump reacts next pass), a timer fired (it may
			// have changed connection state after the pumps reported), or something on this thread woke it.
			bActive = bPumpActivity;
			bImmediate = bPumpsChanged || bTimersFired || bSelfWake;
		}
		else
		{
			bActive = bRanCommands || bPumpActivity || AnyPumpInterestActive();
		}
	}

	// Final drain: commands queued before the stop (and ones they post) still run.
	DrainCommands();
	{
		// Under PostMutex (never held while commands run): every TryPost that accepted a command has enqueued it by
		// now, and every later one is refused. The next drain runs the accepted ones.
		FScopeLock Lock(&PostMutex);
		bFinalDrainDone = true;
	}
	DrainCommands(); // commands accepted between the first drain and the flag
	// New commands are refused from here on. Transports close every stream still open (Unavailable); a
	// TransportThread completion is delivered inline (IsCurrent() is still true), others are posted to their
	// context. Work they try to post here is refused and takes its dropped path.
	RunStopHooks();
	Pumps.Reset();
	{
		// IsCurrent() through a context is false from here on, even with references still alive after an
		// explicit Stop() (guards against OS thread id reuse). Safe: no context call waits on this thread
		// while holding the lock, and no user closure is destroyed under it.
		FScopeLock AliveLock(&Alive->Lock);
		Alive->bRunning = false;
	}
	// Defensive: TryPost refuses every command once bFinalDrainDone is set (under PostMutex), so nothing should be
	// queued here. Never run a leftover (bRunning is already clear, so it would execute off the contract): destroy
	// it unrun and log the drop. Dropping here also stops a queued command holding a thread reference from keeping
	// the object alive forever after an explicit Stop().
	TUniqueFunction<void()> Dropped;
	while (Commands.Dequeue(Dropped))
	{
		Dropped = nullptr;
		LogDroppedCommand(*Alive);
	}
	if (WakeSocket.IsValid())
	{
		// Close the sockets while the Sockets module is certainly alive: StartupModule loads Sockets so it unloads
		// after this module, and module shutdown waits for this loop. Later Wake()s are no-ops. The object itself is
		// deleted with the thread.
		WakeSocket->Shutdown();
	}
	// Nothing below may touch members: a WaitForRunFinished poller may release the last reference as soon as
	// it sees this (the destructor still joins the OS thread before freeing anything).
	bRunFinished = true;
	return 0;
}
}
