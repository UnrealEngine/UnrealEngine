// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DerivedDataBuildLocalExecutor.h"

#include "Algo/Find.h"
#include "Async/ManualResetEvent.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Compression/CompressedBuffer.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/RingBuffer.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildInputs.h"
#include "DerivedDataBuildOutput.h"
#include "DerivedDataBuildTypes.h"
#include "DerivedDataBuildWorker.h"
#include "DerivedDataBuildWorkerFunctionMap.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValue.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IO/IoHash.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/SharedBuffer.h"
#include "Misc/CommandLine.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "Serialization/Archive.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Tasks/Task.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Detail/Channel.h"
#include "UObject/NameTypes.h"

#if PLATFORM_WINDOWS
#include "Algo/Sort.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"
#include "Windows/HideWindowsPlatformTypes.h"
#else
#include "Async/EventCount.h"
#include "HAL/Thread.h"
#include "Misc/MonotonicTime.h"
#endif

#include <atomic>

namespace UE::DerivedData
{

DEFINE_LOG_CATEGORY_STATIC(LogDerivedDataBuildLocalExecutor, Log, All);

class FLocalBuildWorkerExecutor;

static Tasks::ETaskPriority GetTaskPriority(EPriority Priority)
{
	switch (Priority)
	{
	case EPriority::Highest:
	case EPriority::Blocking:
		return Tasks::ETaskPriority::High;
	case EPriority::High:
		return Tasks::ETaskPriority::BackgroundHigh;
	default:
		return Tasks::ETaskPriority::BackgroundNormal;
	}
}

/** Launches the worker with its environment variables added to the environment of this process. */
static FProcHandle CreateWorkerProc(
	const TCHAR* WorkerPath,
	const TCHAR* Params,
	const TCHAR* WorkingDirectory,
	const TMap<FString, FString>& Environment,
	void* JobObject)
{
#if PLATFORM_WINDOWS
	TArray<WCHAR> EnvironmentBlock;
	if (!Environment.IsEmpty())
	{
		// FString comparison and hashing ignore case, as do environment variable names on Windows.
		TArray<FString> Variables;
		if (WCHAR* ParentVariables = ::GetEnvironmentStringsW())
		{
			for (const WCHAR* Variable = ParentVariables; *Variable; Variable += FCStringWide::Strlen(Variable) + 1)
			{
				const FStringView VariableView(Variable);
				// Skip the first character to keep per-drive variables such as "=C:=C:\".
				const int32 NameLen = VariableView.Find(TEXTVIEW("="), 1);
				if (!Environment.Contains(FString(NameLen == INDEX_NONE ? VariableView : VariableView.Left(NameLen))))
				{
					Variables.Emplace(VariableView);
				}
			}
			::FreeEnvironmentStringsW(ParentVariables);
		}
		for (const TPair<FString, FString>& Variable : Environment)
		{
			Variables.Emplace(WriteToString<256>(Variable.Key, TEXT('='), Variable.Value));
		}
		Algo::Sort(Variables);

		for (const FString& Variable : Variables)
		{
			EnvironmentBlock.Append(*Variable, Variable.Len() + 1);
		}
		EnvironmentBlock.Add(TEXT('\0'));
	}

	DWORD CreationFlags = NORMAL_PRIORITY_CLASS | CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW;
	if (JobObject)
	{
		CreationFlags |= CREATE_SUSPENDED;
	}

	STARTUPINFOW StartupInfo{.cb = sizeof(STARTUPINFOW)};
	PROCESS_INFORMATION ProcessInfo{};
	for (int32 Attempt = 1;; ++Attempt)
	{
		// CreateProcessW may modify the command line.
		FString CommandLine = FString::Printf(TEXT("\"%s\" %s"), WorkerPath, Params);
		if (::CreateProcessW(nullptr, CommandLine.GetCharArray().GetData(), nullptr, nullptr, /*bInheritHandles*/ false,
			CreationFlags, EnvironmentBlock.IsEmpty() ? nullptr : EnvironmentBlock.GetData(), WorkingDirectory, &StartupInfo, &ProcessInfo))
		{
			break;
		}

		// Launching many processes at once fails intermittently with these errors.
		const uint32 Error = ::GetLastError();
		if ((Error == ERROR_NOT_ENOUGH_MEMORY || Error == ERROR_OUTOFMEMORY) && Attempt < 10)
		{
			FPlatformProcess::Sleep(0.1f * Attempt);
			continue;
		}

		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
			"Failed to launch '{WorkerPath}' with error {Error} after {Attempts} attempts.", WorkerPath, Error, Attempt);
		return FProcHandle();
	}

	if (JobObject)
	{
		if (!::AssignProcessToJobObject(JobObject, ProcessInfo.hProcess))
		{
			static std::atomic<bool> bLoggedAssignFailure = false;
			if (!bLoggedAssignFailure.exchange(true))
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
					"Failed to assign '{WorkerPath}' to the job object with error {Error}. "
					"Worker processes will outlive this process if it exits abnormally.", WorkerPath, uint32(::GetLastError()));
			}
		}
		::ResumeThread(ProcessInfo.hThread);
	}
	::CloseHandle(ProcessInfo.hThread);
	return FProcHandle(ProcessInfo.hProcess);
#else
	// Detached would prevent the process from being reaped.
	const bool bLaunchDetached = false;
	const bool bLaunchHidden = true;
	const bool bLaunchReallyHidden = true;
	const int PriorityModifier = 0;
	return FPlatformProcess::CreateProc(
		WorkerPath,
		Params,
		bLaunchDetached,
		bLaunchHidden,
		bLaunchReallyHidden,
		nullptr,
		PriorityModifier,
		WorkingDirectory,
		nullptr,
		nullptr);
#endif
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** Notifies the exit of worker processes without a thread for each process. */
class FWorkerProcessMonitor
{
public:
	using FOnProcessExit = TUniqueFunction<void ()>;

	FWorkerProcessMonitor();
	~FWorkerProcessMonitor();

	FWorkerProcessMonitor(const FWorkerProcessMonitor&) = delete;
	FWorkerProcessMonitor& operator=(const FWorkerProcessMonitor&) = delete;

	/** Job object to launch processes into on Windows. Null elsewhere, and when the job object could not be created. */
	[[nodiscard]] void* GetJobObject() const { return JobObject; }

	/** Calls OnExit from an arbitrary thread once the process exits. */
	void Watch(FProcHandle Process, FOnProcessExit&& OnExit);

private:
	void* JobObject = nullptr;

#if PLATFORM_WINDOWS
	struct FWait
	{
		FOnProcessExit OnExit;
		HANDLE WaitHandle = nullptr;
		/** Released by the registering thread and by the callback. The last release unregisters the wait. */
		std::atomic<int32> RefCount = 2;
	};

	static void ReleaseWait(FWait* Wait);
	static void __stdcall OnWaitComplete(void* Context, BOOLEAN bTimedOut);
#else
	struct FWatch
	{
		FProcHandle Process;
		FOnProcessExit OnExit;
	};

	void PollProcesses();

	FMutex Mutex;
	TArray<FWatch> Watches;
	FEventCount WakeEvent;
	TOptional<FThread> Thread;
	bool bStop = false;
#endif
};

#if PLATFORM_WINDOWS

FWorkerProcessMonitor::FWorkerProcessMonitor()
{
	HANDLE Job = ::CreateJobObjectW(nullptr, nullptr);
	if (!Job)
	{
		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
			"Failed to create a job object with error {Error}. "
			"Worker processes will outlive this process if it exits abnormally.", uint32(::GetLastError()));
		return;
	}

	JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
	Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	if (!::SetInformationJobObject(Job, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)))
	{
		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
			"Failed to configure the job object with error {Error}. "
			"Worker processes will outlive this process if it exits abnormally.", uint32(::GetLastError()));
		::CloseHandle(Job);
		return;
	}

	JobObject = Job;
}

FWorkerProcessMonitor::~FWorkerProcessMonitor()
{
	if (JobObject)
	{
		::CloseHandle(JobObject);
	}
}

void FWorkerProcessMonitor::Watch(FProcHandle Process, FOnProcessExit&& OnExit)
{
	FWait* Wait = new FWait{MoveTemp(OnExit)};

	// The callback may run before this returns, so the wait handle is only read by the last release.
	if (::RegisterWaitForSingleObject(&Wait->WaitHandle, Process.Get(), &OnWaitComplete, Wait, INFINITE, WT_EXECUTEONLYONCE))
	{
		ReleaseWait(Wait);
		return;
	}

	UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Error,
		"Failed to register a wait for a worker process with error {Error}. Waiting on the calling thread instead.", uint32(::GetLastError()));
	OnExit = MoveTemp(Wait->OnExit);
	delete Wait;
	FPlatformProcess::WaitForProc(Process);
	OnExit();
}

void FWorkerProcessMonitor::ReleaseWait(FWait* Wait)
{
	if (Wait->RefCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
	{
		// UnregisterWait reports ERROR_IO_PENDING while the callback is running and releases the wait when it returns.
		::UnregisterWait(Wait->WaitHandle);
		delete Wait;
	}
}

void __stdcall FWorkerProcessMonitor::OnWaitComplete(void* Context, BOOLEAN /*bTimedOut*/)
{
	FWait* Wait = static_cast<FWait*>(Context);
	FOnProcessExit OnExit = MoveTemp(Wait->OnExit);
	ReleaseWait(Wait);
	OnExit();
}

#else // PLATFORM_WINDOWS

FWorkerProcessMonitor::FWorkerProcessMonitor() = default;

FWorkerProcessMonitor::~FWorkerProcessMonitor()
{
	{
		TUniqueLock Lock(Mutex);
		bStop = true;
	}
	WakeEvent.Notify();
	if (Thread)
	{
		Thread->Join();
	}
}

void FWorkerProcessMonitor::Watch(FProcHandle Process, FOnProcessExit&& OnExit)
{
	TUniqueLock Lock(Mutex);
	Watches.Add({Process, MoveTemp(OnExit)});
	if (!Thread)
	{
		Thread.Emplace(TEXT("LocalBuildWorkerMonitor"), [this] { PollProcesses(); });
	}
	WakeEvent.Notify();
}

void FWorkerProcessMonitor::PollProcesses()
{
	constexpr FMonotonicTimeSpan PollInterval = FMonotonicTimeSpan::FromMilliseconds(10.0);
	TArray<FOnProcessExit> Exited;
	for (;;)
	{
		const FEventCountToken WakeToken = WakeEvent.PrepareWait();
		bool bIdle;
		{
			TUniqueLock Lock(Mutex);
			if (bStop)
			{
				return;
			}
			for (int32 Index = 0; Index < Watches.Num();)
			{
				if (FPlatformProcess::IsProcRunning(Watches[Index].Process))
				{
					++Index;
				}
				else
				{
					Exited.Add(MoveTemp(Watches[Index].OnExit));
					Watches.RemoveAtSwap(Index);
				}
			}
			bIdle = Watches.IsEmpty();
		}
		for (FOnProcessExit& OnExit : Exited)
		{
			OnExit();
		}
		Exited.Reset();
		if (bIdle)
		{
			WakeEvent.Wait(WakeToken);
		}
		else
		{
			WakeEvent.WaitFor(WakeToken, PollInterval);
		}
	}
}

#endif // PLATFORM_WINDOWS

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A build action that is queued for, running in, or completing from a local worker process. */
class FLocalBuildExecutionRequest final : public FRequestBase
{
public:
	FLocalBuildExecutionRequest(
		FLocalBuildWorkerExecutor& InExecutor,
		const FBuildWorker& InWorker,
		const FBuildAction& InAction,
		const FOptionalBuildInputs& InInputs,
		const FBuildPolicy& InPolicy,
		IBuild& InBuildSystem,
		IRequestOwner& InOwner,
		FOnBuildWorkerActionComplete&& InOnComplete);

	[[nodiscard]] EPriority GetPriority() const { return Priority.load(std::memory_order_relaxed); }
	void SetPriority(EPriority Priority) final;

	void Cancel() final;
	void Wait() final { CompletionEvent.Wait(); }

	/** Launches the worker process. Called once by the executor, from a task, after it has acquired a process slot. */
	void Launch();

	/** Completes without having acquired a process slot. Called by the executor for requests that will never launch. */
	void CompleteWithoutLaunch(EStatus Status);

private:
	friend class FLocalBuildWorkerExecutor;

	enum class EState : uint8
	{
		Pending,
		Running,
		Exited,
		Completed,
	};

	void FailLaunch(EStatus Status);
	[[nodiscard]] bool WriteInputs() const;
	[[nodiscard]] bool WriteAction() const;
	[[nodiscard]] FOptionalBuildOutput LoadOutput() const;
	void OnProcessExit();
	void CompleteFromProcess();
	void Complete(FOptionalBuildOutput&& Output, EStatus Status);

	FLocalBuildWorkerExecutor& Executor;
	const FBuildWorker& Worker;
	FBuildAction Action;
	FOptionalBuildInputs Inputs;
	FBuildPolicy Policy;
	IBuild& BuildSystem;
	IRequestOwner& Owner;
	FOnBuildWorkerActionComplete OnComplete;

	TStringBuilder<256> WorkerPath;
	TStringBuilder<256> BuildRoot;

	FMutex Mutex;
	FProcHandle Process;
	EState State = EState::Pending;
	std::atomic<EPriority> Priority;
	std::atomic<bool> bCancelPending = false;
	FManualResetEvent CompletionEvent;
	const uint64 QueueStartCycles = FPlatformTime::Cycles64();
	uint64 ProcessStartCycles = 0;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Executes build actions in local worker processes, with one process for each action.
 *
 * This is not meant to be used in production, and is primarily a debugging aid.
 */
class FLocalBuildWorkerExecutor final : public IBuildWorkerExecutor
{
public:
	FLocalBuildWorkerExecutor()
		: ProcessLimit(CalculateProcessLimit())
	{
		// Delete previous local execution state from the primary process.
		if (GetMultiprocessId() == 0)
		{
			TStringBuilder<256> DeleteRoot(InPlace, SandboxRoot, '.', FGuid::NewGuid());
			if (IFileManager::Get().DirectoryExists(*SandboxRoot))
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Display, "Deleting existing local execution state from '{SandboxRoot}'.", *SandboxRoot);
				IFileManager::Get().Move(*DeleteRoot, *SandboxRoot);
				IFileManager::Get().DeleteDirectory(*DeleteRoot, /*bRequireExists*/ false, /*bTree*/ true);
			}
		}

		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Display, "Local execution is limited to {ProcessLimit} concurrent worker processes.", ProcessLimit);

		IModularFeatures::Get().RegisterModularFeature(IBuildWorkerExecutor::FeatureName, this);
	}

	~FLocalBuildWorkerExecutor() final
	{
		IModularFeatures::Get().UnregisterModularFeature(IBuildWorkerExecutor::FeatureName, this);

		// Reject new requests before releasing the actions that are waiting for workers, so that none of them launch.
		{
			TUniqueLock Lock(QueueMutex);
			bShutDown = true;
		}
		FunctionWorkers.ShutDown();
		CancelRequests();
	}

	void AddWorker(TNotNull<const FBuildWorker*> Worker) final
	{
		if (Algo::Find(GetHostPlatforms(), Worker->GetHostPlatform()))
		{
			FunctionWorkers.AddWorker(Worker);
		}
	}

	void RemoveWorker(TNotNull<const FBuildWorker*> Worker) final
	{
		if (Algo::Find(GetHostPlatforms(), Worker->GetHostPlatform()))
		{
			FunctionWorkers.RemoveWorker(Worker);
		}
	}

	void SetWorkersPending(bool bPending) final
	{
		FunctionWorkers.SetWorkersPending(bPending);
	}

	void Build(
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete) final
	{
		FunctionWorkers.FindWorker(Action, Owner,
			[this, Action, Inputs, Policy, &BuildSystem, &Owner, OnComplete = MoveTemp(OnComplete)](const FBuildWorker* Worker, EStatus Status) mutable
			{
				if (!Worker)
				{
					return OnComplete({Action.GetKey(), {}, {}, Status});
				}
				BuildWithWorker(*Worker, Action, Inputs, Policy, BuildSystem, Owner, MoveTemp(OnComplete));
			});
	}

	void BuildWithWorker(
		const FBuildWorker& Worker,
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete)
	{
		// Every input must be available in this process to be written to the build root.
		TArray<FUtf8StringView> MissingInputs;
		Action.IterateInputs([&Inputs, &MissingInputs](FUtf8StringView Key, const FIoHash& RawHash, uint64 RawSize)
		{
			if (Inputs.IsNull() || Inputs.Get().FindInput(Key).IsNull())
			{
				MissingInputs.Emplace(Key);
			}
		});

		if (!MissingInputs.IsEmpty())
		{
			return OnComplete({Action.GetKey(), {}, MissingInputs, EStatus::Ok});
		}

		Enqueue(new FLocalBuildExecutionRequest(*this, Worker, Action, Inputs, Policy, BuildSystem, Owner, MoveTemp(OnComplete)));
	}

	void Enqueue(TRefCountPtr<FLocalBuildExecutionRequest>&& Request)
	{
		bool bLaunch = false;
		bool bCancel = false;
		{
			TUniqueLock Lock(QueueMutex);
			// A cancel that ran after Begin and before this could not find the request in a queue.
			if (bShutDown || Request->bCancelPending.load(std::memory_order_relaxed) || Request->Owner.IsCanceled())
			{
				bCancel = true;
			}
			else
			{
				ActiveRequests.Add(Request);
				if (RunningCount < ProcessLimit || Request->GetPriority() == EPriority::Blocking)
				{
					AcquireProcessSlotLocked();
					bLaunch = true;
				}
				else
				{
					Queues[uint8(Request->GetPriority())].Add(Request);
				}
			}
		}
		if (bCancel)
		{
			Request->CompleteWithoutLaunch(EStatus::Canceled);
		}
		else if (bLaunch)
		{
			Request->Launch();
		}
	}

	[[nodiscard]] bool ManifestWorker(const FBuildWorker& Worker, FStringBuilderBase& OutPath)
	{
		OutPath.Reset();
		FPathViews::Append(OutPath, SandboxRoot, TEXTVIEW("Workers"), Worker.GetKey().Hash);

		// Return if a worker exists with this worker hash.
		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.DirectoryExists(*OutPath))
		{
			return true;
		}

		// Allow the first thread in this process to manifest the worker and have the others wait.
		// Multiple processes may race to rename their temporary directory.
		bool bWaitForManifest = false;
		FManifestWorkerState* State;
		{
			TUniqueLock Lock(ManifestingWorkersMutex);
			TUniquePtr<FManifestWorkerState>& StatePtr = ManifestingWorkers.FindOrAdd(Worker.GetKey());
			if (StatePtr)
			{
				bWaitForManifest = true;
			}
			else
			{
				StatePtr = MakeUnique<FManifestWorkerState>();
			}
			State = StatePtr.Get();
			++State->RefCount;
		}
		ON_SCOPE_EXIT
		{
			TUniqueLock Lock(ManifestingWorkersMutex);
			if (--State->RefCount == 0)
			{
				ManifestingWorkers.Remove(Worker.GetKey());
			}
		};
		if (bWaitForManifest)
		{
			State->ReadyEvent.Wait();
			return State->bOk;
		}

		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Display,
			"Manifesting build worker {WorkerName} in '{WorkerPath}'...", Worker.GetName(), OutPath);
		State->bOk = Worker.Extract(OutPath);
		State->ReadyEvent.Notify();
		return State->bOk;
	}

	/** Creates a unique scratch directory path for a build at {SandboxRoot}/Builds/######/####. */
	void CreateBuildRoot(FStringBuilderBase& OutBuildRoot)
	{
		const int32 SerialNo = ++BuildSerialNo;
		TStringBuilder<8> OuterDir, InnerDir;
		OuterDir.Appendf(TEXT("%02d%04d"), GetMultiprocessId(), SerialNo / 10000);
		InnerDir.Appendf(TEXT("%04d"), SerialNo % 10000);
		OutBuildRoot.Reset();
		FPathViews::Append(OutBuildRoot, SandboxRoot, TEXTVIEW("Builds"), OuterDir, InnerDir);
	}

	[[nodiscard]] FWorkerProcessMonitor& GetProcessMonitor()
	{
		return ProcessMonitor;
	}

	/** Releases a process slot and launches the highest priority queued request if a slot is available. */
	void ReleaseProcessSlot()
	{
		TRefCountPtr<FLocalBuildExecutionRequest> Next;
		{
			TUniqueLock Lock(QueueMutex);
			--RunningCount;
			if (!bShutDown && RunningCount < ProcessLimit)
			{
				Next = PopQueuedRequest();
				if (Next)
				{
					AcquireProcessSlotLocked();
				}
			}
		}
		if (Next)
		{
			Tasks::Launch(TEXT("LocalBuildWorkerLaunch"), [Next] { Next->Launch(); }, GetTaskPriority(Next->GetPriority()));
		}
	}

	/** Removes the request from the queue, returning false if it is not queued. */
	[[nodiscard]] bool TryRemoveQueuedRequest(FLocalBuildExecutionRequest* Request)
	{
		TUniqueLock Lock(QueueMutex);
		return RemoveQueuedRequestLocked(Request);
	}

	/** Changes the priority of the request, moving it between queues if it is queued. Returns true if the caller must launch it. */
	[[nodiscard]] bool SetRequestPriority(FLocalBuildExecutionRequest* Request, EPriority NewPriority)
	{
		TUniqueLock Lock(QueueMutex);
		const EPriority OldPriority = Request->GetPriority();
		if (OldPriority == NewPriority)
		{
			return false;
		}
		if (RemoveQueuedRequestLocked(Request))
		{
			Request->Priority.store(NewPriority, std::memory_order_relaxed);
			if (NewPriority == EPriority::Blocking)
			{
				AcquireProcessSlotLocked();
				return true;
			}
			Queues[uint8(NewPriority)].Add(Request);
		}
		else
		{
			Request->Priority.store(NewPriority, std::memory_order_relaxed);
		}
		return false;
	}

	void OnRequestComplete(FLocalBuildExecutionRequest* Request)
	{
		TUniqueLock Lock(QueueMutex);
		ActiveRequests.Remove(Request);
	}

	TConstArrayView<FUtf8StringView> GetHostPlatforms() const final
	{
		static constexpr FUtf8StringView HostPlatforms[]{UTF8TEXTVIEW("Win64")};
		return HostPlatforms;
	}

	void DumpStats()
	{
		const uint64 SucceededCount = Stats.SucceededCount.load(std::memory_order_relaxed);
		const uint64 FailedCount = Stats.FailedCount.load(std::memory_order_relaxed);
		const uint64 CanceledCount = Stats.CanceledCount.load(std::memory_order_relaxed);
		const uint64 RequestCount = SucceededCount + FailedCount + CanceledCount;
		if (RequestCount == 0)
		{
			return;
		}
		int32 PeakRunningCount;
		{
			TUniqueLock Lock(QueueMutex);
			PeakRunningCount = Stats.PeakRunningCount;
		}
		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Display,
			"Local execution completed {RequestCount:L} requests with {SucceededCount:L} succeeded, {FailedCount:L} failed, "
			"and {CanceledCount:L} canceled. It launched {LaunchedCount:L} worker processes with {PeakRunningCount:L} running at peak. "
			"Requests waited {QueueSeconds:.3Lf} s in total for a process slot and processes ran for {ProcessSeconds:.3Lf} s in total.",
			RequestCount,
			SucceededCount,
			FailedCount,
			CanceledCount,
			Stats.LaunchedCount.load(std::memory_order_relaxed),
			PeakRunningCount,
			FPlatformTime::ToSeconds64(Stats.QueueCycles.load(std::memory_order_relaxed)),
			FPlatformTime::ToSeconds64(Stats.ProcessCycles.load(std::memory_order_relaxed)));
	}

	struct FStats
	{
		std::atomic<uint64> LaunchedCount = 0;
		std::atomic<uint64> SucceededCount = 0;
		std::atomic<uint64> FailedCount = 0;
		std::atomic<uint64> CanceledCount = 0;
		std::atomic<uint64> QueueCycles = 0;
		std::atomic<uint64> ProcessCycles = 0;
		/** Guarded by QueueMutex. */
		int32 PeakRunningCount = 0;
	};

	FStats Stats;

private:
	struct FManifestWorkerState
	{
		int32 RefCount = 0;
		bool bOk = false;
		FManualResetEvent ReadyEvent;
	};

	/**
	 * Cook workers receive their share of the cores through -PhysicalCoreLimit, which the platform applies to the core
	 * count, but the cook coordinator does not apply its share to the platform. Divide by the process count for it.
	 * This is a placeholder until the limit accounts for the concurrency of each worker process.
	 */
	[[nodiscard]] static int32 CalculateProcessLimit()
	{
		int32 ProcessLimit = FPlatformMisc::NumberOfCoresIncludingHyperthreads();
		int32 CookProcessCount = 0;
		if (GetMultiprocessId() == 0 &&
			FParse::Value(FCommandLine::Get(), TEXT("-CookProcessCount="), CookProcessCount) && CookProcessCount > 1)
		{
			ProcessLimit = FMath::DivideAndRoundUp(ProcessLimit, CookProcessCount);
		}
		FParse::Value(FCommandLine::Get(), TEXT("-LocalExecMaxProcesses="), ProcessLimit);
		return FMath::Max(ProcessLimit, 1);
	}

	void AcquireProcessSlotLocked()
	{
		++RunningCount;
		Stats.PeakRunningCount = FMath::Max(Stats.PeakRunningCount, RunningCount);
	}

	[[nodiscard]] TRefCountPtr<FLocalBuildExecutionRequest> PopQueuedRequest()
	{
		for (int32 Index = int32(UE_ARRAY_COUNT(Queues)) - 1; Index >= 0; --Index)
		{
			if (!Queues[Index].IsEmpty())
			{
				return Queues[Index].PopFrontValue();
			}
		}
		return nullptr;
	}

	[[nodiscard]] bool RemoveQueuedRequestLocked(FLocalBuildExecutionRequest* Request)
	{
		const EPriority Priority = Request->GetPriority();
		if (Priority == EPriority::Blocking)
		{
			return false;
		}
		TRingBuffer<TRefCountPtr<FLocalBuildExecutionRequest>>& Queue = Queues[uint8(Priority)];
		for (int32 Index = 0, Num = Queue.Num(); Index < Num; ++Index)
		{
			if (Queue[Index].GetReference() == Request)
			{
				Queue.RemoveAt(Index);
				return true;
			}
		}
		return false;
	}

	/** Cancels every queued and running request and returns once they have completed. */
	void CancelRequests()
	{
		TArray<TRefCountPtr<FLocalBuildExecutionRequest>> Requests;
		{
			TUniqueLock Lock(QueueMutex);
			Requests = ActiveRequests.Array();
		}
		for (const TRefCountPtr<FLocalBuildExecutionRequest>& Request : Requests)
		{
			Request->Cancel();
		}
	}

	FString SandboxRoot = FPaths::EngineSavedDir() / TEXT("LocalExec");
	TMap<FBuildWorkerKey, TUniquePtr<FManifestWorkerState>> ManifestingWorkers;
	FMutex ManifestingWorkersMutex;
	FBuildWorkerFunctionMap FunctionWorkers{UTF8TEXTVIEW("local")};
	FWorkerProcessMonitor ProcessMonitor;
	std::atomic<int32> BuildSerialNo = 0;

	/** Guards the queues, the active requests, the running count, and the shutdown flag. */
	FMutex QueueMutex;
	/** Requests waiting for a process slot, indexed by priority. Blocking requests never wait. */
	TRingBuffer<TRefCountPtr<FLocalBuildExecutionRequest>> Queues[uint8(EPriority::Blocking)];
	TSet<TRefCountPtr<FLocalBuildExecutionRequest>> ActiveRequests;
	int32 RunningCount = 0;
	const int32 ProcessLimit;
	bool bShutDown = false;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FLocalBuildExecutionRequest::FLocalBuildExecutionRequest(
	FLocalBuildWorkerExecutor& InExecutor,
	const FBuildWorker& InWorker,
	const FBuildAction& InAction,
	const FOptionalBuildInputs& InInputs,
	const FBuildPolicy& InPolicy,
	IBuild& InBuildSystem,
	IRequestOwner& InOwner,
	FOnBuildWorkerActionComplete&& InOnComplete)
	: Executor(InExecutor)
	, Worker(InWorker)
	, Action(InAction)
	, Inputs(InInputs)
	, Policy(InPolicy)
	, BuildSystem(InBuildSystem)
	, Owner(InOwner)
	, OnComplete(MoveTemp(InOnComplete))
	, Priority(InOwner.GetPriority())
{
	Owner.Begin(this);
}

void FLocalBuildExecutionRequest::SetPriority(EPriority NewPriority)
{
	TDynamicUniqueLock Lock(Mutex);
	if (State == EState::Completed || !Executor.SetRequestPriority(this, NewPriority))
	{
		return;
	}

	// The task executes inline when there are no task workers, and Launch acquires the lock.
	Lock.Unlock();
	Tasks::Launch(TEXT("LocalBuildWorkerLaunch"),
		[Self = TRefCountPtr<FLocalBuildExecutionRequest>(this)] { Self->Launch(); },
		GetTaskPriority(EPriority::Blocking));
}

void FLocalBuildExecutionRequest::Cancel()
{
	bCancelPending.store(true, std::memory_order_relaxed);

	TDynamicUniqueLock Lock(Mutex);
	switch (State)
	{
	case EState::Pending:
		// A pending request that is not queued is being enqueued or launched, and both check for cancellation.
		if (Executor.TryRemoveQueuedRequest(this))
		{
			Lock.Unlock();
			return CompleteWithoutLaunch(EStatus::Canceled);
		}
		break;
	case EState::Running:
		FPlatformProcess::TerminateProc(Process, /*KillTree*/ true);
		break;
	case EState::Exited:
	case EState::Completed:
		break;
	}
	Lock.Unlock();

	Wait();
}

void FLocalBuildExecutionRequest::Launch()
{
	Executor.Stats.QueueCycles.fetch_add(FPlatformTime::Cycles64() - QueueStartCycles, std::memory_order_relaxed);

	if (bCancelPending.load(std::memory_order_relaxed))
	{
		return FailLaunch(EStatus::Canceled);
	}

	if (!Executor.ManifestWorker(Worker, WorkerPath))
	{
		return FailLaunch(EStatus::Error);
	}
	FPathViews::Append(WorkerPath, Worker.GetPath());

	Executor.CreateBuildRoot(BuildRoot);

	if (!WriteInputs() || !WriteAction())
	{
		return FailLaunch(EStatus::Error);
	}

	// Paths in the worker environment are relative to the directory containing the worker executable.
	TMap<FString, FString> Environment;
	Worker.IterateEnvironment([&Environment, this](FUtf8StringView Name, FUtf8StringView Value)
	{
		FString EnvironmentValue(Value);
		if (EnvironmentValue.StartsWith(TEXT(".")))
		{
			EnvironmentValue = FPaths::ConvertRelativePathToFull(FString(FPathViews::GetPath(WorkerPath)) / EnvironmentValue);
			FPaths::MakePlatformFilename(EnvironmentValue);
		}
		Environment.Emplace(FString(Name), MoveTemp(EnvironmentValue));
	});

	FWorkerProcessMonitor& ProcessMonitor = Executor.GetProcessMonitor();
	FProcHandle ProcHandle = CreateWorkerProc(*WorkerPath, TEXT("-Build=Build.action"), *BuildRoot, Environment, ProcessMonitor.GetJobObject());
	if (!ProcHandle.IsValid())
	{
		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
			"Failed to launch worker {WorkerName} for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
			Worker.GetName(), Action.GetName(), BuildRoot, WorkerPath);
		return FailLaunch(EStatus::Error);
	}

	Executor.Stats.LaunchedCount.fetch_add(1, std::memory_order_relaxed);

	{
		TUniqueLock Lock(Mutex);
		Process = ProcHandle;
		State = EState::Running;
		ProcessStartCycles = FPlatformTime::Cycles64();
		if (bCancelPending.load(std::memory_order_relaxed))
		{
			FPlatformProcess::TerminateProc(Process, /*KillTree*/ true);
		}
	}

	ProcessMonitor.Watch(ProcHandle, [Self = TRefCountPtr<FLocalBuildExecutionRequest>(this)] { Self->OnProcessExit(); });
}

void FLocalBuildExecutionRequest::CompleteWithoutLaunch(EStatus Status)
{
	Executor.Stats.QueueCycles.fetch_add(FPlatformTime::Cycles64() - QueueStartCycles, std::memory_order_relaxed);
	Complete({}, Status);
}

void FLocalBuildExecutionRequest::FailLaunch(EStatus Status)
{
	Executor.ReleaseProcessSlot();
	Complete({}, Status);
}

bool FLocalBuildExecutionRequest::WriteInputs() const
{
	if (Inputs.IsNull())
	{
		return true;
	}

	bool bOk = true;
	Inputs.Get().IterateInputs([this, &bOk](FUtf8StringView Key, const FCompressedBuffer& Buffer)
	{
		TStringBuilder<256> Path;
		FPathViews::Append(Path, BuildRoot, TEXT("Inputs"), FIoHash(Buffer.GetRawHash()));
		if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_Silent)})
		{
			Buffer.Save(*Ar);
		}
		else
		{
			UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
				"Failed to open '{Path}' to write input for build worker {WorkerName} for '{Name}'.",
				Path, Worker.GetName(), Action.GetName());
			bOk = false;
		}
	});
	return bOk;
}

bool FLocalBuildExecutionRequest::WriteAction() const
{
	TStringBuilder<256> Path;
	FPathViews::Append(Path, BuildRoot, TEXT("Build.action"));
	if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_Silent)})
	{
		FCbWriter Writer;
		Action.Save(Writer);
		Writer.Save(*Ar);
		return true;
	}

	UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
		"Failed to open '{Path}' to write action for build worker {WorkerName} for '{Name}'.",
		Path, Worker.GetName(), Action.GetName());
	return false;
}

FOptionalBuildOutput FLocalBuildExecutionRequest::LoadOutput() const
{
	FOptionalBuildOutput RemoteBuildOutput;
	{
		TStringBuilder<256> Path;
		FPathViews::Append(Path, BuildRoot, TEXT("Build.output"));
		if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)})
		{
			FCbObject BuildOutput = LoadCompactBinary(*Ar).AsObject();
			if (Ar->IsError())
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
					"Worker {WorkerName} build output '{Path}' is not valid compact binary for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
					Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath);
				return {};
			}
			RemoteBuildOutput = FBuildOutput::Load(Action.GetName(), Action.GetFunction(), BuildOutput);
		}
		if (RemoteBuildOutput.IsNull())
		{
			UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
				"Worker {WorkerName} is missing build output '{Path}' for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
				Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath);
			return {};
		}
	}

	FBuildOutputBuilder OutputBuilder = BuildSystem.CreateOutput(Action.GetName(), Action.GetFunction());
	for (const FValueWithId& Value : RemoteBuildOutput.Get().GetValues())
	{
		if (EnumHasAnyFlags(Policy.GetValuePolicy(Value.GetId()), EBuildPolicy::SkipData))
		{
			OutputBuilder.AddValue(Value.GetId(), Value);
		}
		else
		{
			FCompressedBuffer OutputData;

			TStringBuilder<128> Path;
			FPathViews::Append(Path, BuildRoot, TEXT("Outputs"), FIoHash(Value.GetRawHash()));
			if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)})
			{
				OutputData = FCompressedBuffer::Load(*Ar);
			}

			if (OutputData.IsNull())
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
					"Worker {WorkerName} is missing build output data '{Path}' for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
					Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath);
				return {};
			}

			if (OutputData.GetRawHash() != Value.GetRawHash() || OutputData.GetRawSize() != Value.GetRawSize())
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
					"Worker {WorkerName} has mismatched build output data at '{Path}' for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'. "
					"Expected hash {ExpectedHash} and size {ExpectedSize}. "
					"Received hash {ReceivedHash} and size {ReceivedSize}.",
					Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath,
					Value.GetRawHash(), Value.GetRawSize(),
					OutputData.GetRawHash(), OutputData.GetRawSize());
				return {};
			}

			OutputBuilder.AddValue(Value.GetId(), FValue(MoveTemp(OutputData)));
		}
	}

	return OutputBuilder.Build();
}

void FLocalBuildExecutionRequest::OnProcessExit()
{
	// Called from the process monitor. Load the output and complete from a task because completion
	// continues the build job, which may store to the cache synchronously.
	Tasks::Launch(TEXT("LocalBuildWorkerExit"),
		[Self = TRefCountPtr<FLocalBuildExecutionRequest>(this)] { Self->CompleteFromProcess(); },
		GetTaskPriority(GetPriority()));
}

void FLocalBuildExecutionRequest::CompleteFromProcess()
{
	int32 ExitCode = -1;
	bool bHasExitCode;
	{
		TUniqueLock Lock(Mutex);
		bHasExitCode = FPlatformProcess::GetProcReturnCode(Process, &ExitCode);
		FPlatformProcess::CloseProc(Process);
		State = EState::Exited;
	}
	Executor.Stats.ProcessCycles.fetch_add(FPlatformTime::Cycles64() - ProcessStartCycles, std::memory_order_relaxed);
	Executor.ReleaseProcessSlot();

	if (bCancelPending.load(std::memory_order_relaxed))
	{
		return Complete({}, EStatus::Canceled);
	}

	if (!bHasExitCode || ExitCode != 0)
	{
		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
			"Worker {WorkerName} exited with code {ExitCode} for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
			Worker.GetName(), ExitCode, Action.GetName(), BuildRoot, WorkerPath);
		return Complete({}, EStatus::Error);
	}

	FOptionalBuildOutput Output = LoadOutput();
	if (Output.IsNull())
	{
		return Complete({}, EStatus::Error);
	}
	return Complete(MoveTemp(Output), EStatus::Ok);
}

void FLocalBuildExecutionRequest::Complete(FOptionalBuildOutput&& Output, EStatus Status)
{
	switch (Status)
	{
	case EStatus::Ok:
		Executor.Stats.SucceededCount.fetch_add(1, std::memory_order_relaxed);
		break;
	case EStatus::Canceled:
		Executor.Stats.CanceledCount.fetch_add(1, std::memory_order_relaxed);
		break;
	default:
		Executor.Stats.FailedCount.fetch_add(1, std::memory_order_relaxed);
		break;
	}

	// Acquiring the lock waits for any cancel or priority change that is using the executor.
	// The completed state stops later ones from using it.
	// Nothing after leaving the active requests may access the executor because the
	// executor destructor waits only for the requests that it finds there.
	{
		TUniqueLock Lock(Mutex);
		State = EState::Completed;
	}
	Executor.OnRequestComplete(this);
	const TRefCountPtr<IRequest> Self = Owner.End(this, [this, &Output, Status]
	{
		OnComplete({Action.GetKey(), MoveTemp(Output), {}, Status});
	});
	CompletionEvent.Notify();
}

} // UE::DerivedData

TOptional<UE::DerivedData::FLocalBuildWorkerExecutor> GLocalBuildWorkerExecutor;

void InitDerivedDataBuildLocalExecutor()
{
	if (!GLocalBuildWorkerExecutor.IsSet())
	{
		GLocalBuildWorkerExecutor.Emplace();
	}
}

void ShutdownDerivedDataBuildLocalExecutor()
{
	GLocalBuildWorkerExecutor.Reset();
}

void DumpDerivedDataBuildLocalExecutorStats()
{
	static bool bHasRun = false;
	if (GLocalBuildWorkerExecutor.IsSet() && !bHasRun)
	{
		bHasRun = true;
		GLocalBuildWorkerExecutor->DumpStats();
	}
}
