// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if UE_AUTORTFM

#include "Sanitizer.h"

#if AUTORTFM_SANITIZER

#include "AutoRTFM.h"
#include "AutoRTFM/CAPI.h"
#include "CallstackTree.h"
#include "ExternAPI.h"
#include "IntervalTree.h"
#include "StackRange.h"
#include "Utils.h"

#include <mutex>
#include <stdlib.h>

#if AUTORTFM_PLATFORM_WINDOWS
#include "WindowsHeader.h"
#endif
#if AUTORTFM_PLATFORM_LINUX
#include <sched.h>
#endif

#if __has_include(<sanitizer/asan_interface.h>)
#include <sanitizer/asan_interface.h>
#if defined(__SANITIZE_ADDRESS__)
#define AUTORTFM_SANITIZER_CHECK_ASAN_FAKE_STACKS 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define AUTORTFM_SANITIZER_CHECK_ASAN_FAKE_STACKS 1
#endif
#endif
#endif

#ifndef AUTORTFM_SANITIZER_CHECK_ASAN_FAKE_STACKS
#define AUTORTFM_SANITIZER_CHECK_ASAN_FAKE_STACKS 0
#endif

// Disables other saniziers like EpicTSAN.
#define DISABLE_SANITIZER_INSTRUMENTATION __attribute__((disable_sanitizer_instrumentation))

namespace AutoRTFM::Sanitizer
{

DISABLE_SANITIZER_INSTRUMENTATION UE_AUTORTFM_FORCEINLINE static bool HasThreadLocalStorage()
{
#if AUTORTFM_PLATFORM_WINDOWS
	// LdrShutdownThread clears TEB::ThreadLocalStoragePointer (offset 0x58 on x64 and ARM64) before the NtTerminateThread hook runs.
	constexpr size_t ThreadLocalStoragePointerOffset = 0x58;
	if (*reinterpret_cast<void* const*>(reinterpret_cast<const char*>(NtCurrentTeb()) + ThreadLocalStoragePointerOffset) == nullptr)
	{
		return false;
	}
	// Keep the compiler from hoisting any subsequent thread_local read ahead of the null check.
	asm volatile("" ::: "memory");
#endif
	return true;
}

// Returns true if Address is stack memory within StackRange. ASan's detect_stack_use_after_return moves locals onto a
// heap-allocated fake stack, so a fake stack address is mapped back to its real frame first, as FTransaction::IsOnStack does.
DISABLE_SANITIZER_INSTRUMENTATION static bool IsOnStack(const FStackRange& StackRange, const void* Address)
{
	if (StackRange.Contains(Address))
	{
		return true;
	}

#if AUTORTFM_SANITIZER_CHECK_ASAN_FAKE_STACKS
	if (void* FakeStack = __asan_get_current_fake_stack())
	{
		void* Beg = nullptr;
		void* End = nullptr;
		void* RealAddress = __asan_addr_is_in_fake_stack(FakeStack, const_cast<void*>(Address), &Beg, &End);
		return RealAddress && StackRange.Contains(RealAddress);
	}
#endif

	return false;
}

// Loads Atomic without using functions that would call into EpicTSAN.
template <int Order = __ATOMIC_SEQ_CST, typename T>
DISABLE_SANITIZER_INSTRUMENTATION UE_AUTORTFM_FORCEINLINE T UninstrumentedLoad(const std::atomic<T>& Atomic)
{
	static_assert(sizeof(std::atomic<T>) == sizeof(T) && alignof(std::atomic<T>) >= alignof(T));
	T Value;
	__atomic_load(reinterpret_cast<const T*>(&Atomic), &Value, Order);
	return Value;
}

// Stores Value to Atomic without using functions that would call into EpicTSAN.
template <int Order = __ATOMIC_SEQ_CST, typename T>
DISABLE_SANITIZER_INSTRUMENTATION UE_AUTORTFM_FORCEINLINE void UninstrumentedStore(std::atomic<T>& Atomic, T Value)
{
	__atomic_store(reinterpret_cast<T*>(&Atomic), &Value, Order);
}

// A very simple spin lock that intentionally avoids using any primitive that
// EpicTSAN will instrument, otherwise the sanitizers will bounce between EpicTSAN
// and this AutoRTFM sanitizer until the stack overflows.
struct FUninstrumentedSpinLock
{
	DISABLE_SANITIZER_INSTRUMENTATION void lock()
	{
		static_assert(sizeof(std::atomic<bool>) == sizeof(bool) && alignof(std::atomic<bool>) >= alignof(bool));

		for (size_t SpinCount = 0;; SpinCount++)
		{
			// Read the lock before trying to take it, so that waiters spin on a shared copy of
			// the cache line instead of each taking exclusive ownership of it every iteration
			// for a read-modify-write that is going to fail anyway.
			if (!UninstrumentedLoad<__ATOMIC_RELAXED>(Locked))
			{
				// The builtin reports whether the exchange took place, which is to say whether
				// this thread is the one that turned the lock from free to held. Taking it
				// acquires, pairing with the release in unlock(). Failing to take it needs no
				// ordering, because this thread does not enter the critical section.
				bool bExpected = false;
				if (__atomic_compare_exchange_n(
						reinterpret_cast<bool*>(&Locked), &bExpected, true, /* Weak */ false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
				{
					return;
				}
			}

			// This lock is held across callstack tree walks, so a waiter can be here long
			// enough that spinning stops being worthwhile.
			if (SpinCount < SpinsBeforeYield)
			{
#if AUTORTFM_ARCHITECTURE_X64
				__builtin_ia32_pause();
#elif AUTORTFM_ARCHITECTURE_ARM64
				__builtin_arm_yield();
#endif
			}
			else
			{
#if AUTORTFM_PLATFORM_WINDOWS
				SwitchToThread();
#elif AUTORTFM_PLATFORM_LINUX
				sched_yield();
#endif
			}
		}
	}

	DISABLE_SANITIZER_INSTRUMENTATION void unlock()
	{
		UninstrumentedStore<__ATOMIC_RELEASE>(Locked, false);
	}

private:
	// How many times to spin before handing the processor over to another thread.
	static constexpr size_t SpinsBeforeYield = 64;

	std::atomic<bool> Locked{false};
};

struct AUTORTFM_INTERNAL FOSAllocator
{
	DISABLE_SANITIZER_INSTRUMENTATION static void* Allocate(size_t Size, size_t Alignment)
	{
		void* Ptr = malloc(Size);
		AUTORTFM_ASSERT(Ptr);
		AUTORTFM_ASSERT((reinterpret_cast<uintptr_t>(Ptr) & (Alignment - 1)) == 0);
		return Ptr;
	}

	DISABLE_SANITIZER_INSTRUMENTATION static void* Reallocate(
		void* Pointer, size_t Size, size_t Alignment, [[maybe_unused]] size_t PreviousSize)
	{
		void* Ptr = realloc(Pointer, Size);
		AUTORTFM_ASSERT(Ptr);
		AUTORTFM_ASSERT((reinterpret_cast<uintptr_t>(Ptr) & (Alignment - 1)) == 0);
		return Ptr;
	}

	DISABLE_SANITIZER_INSTRUMENTATION static void* AllocateZeroed(size_t Size, size_t Alignment)
	{
		void* Ptr = calloc(1, Size);
		AUTORTFM_ASSERT(Ptr);
		AUTORTFM_ASSERT((reinterpret_cast<uintptr_t>(Ptr) & (Alignment - 1)) == 0);
		return Ptr;
	}

	DISABLE_SANITIZER_INSTRUMENTATION static void Free(void* Ptr, [[maybe_unused]] size_t Size)
	{
		free(Ptr);
	}
};
static_assert(Allocator<FOSAllocator>);

// Maximum number of closed write entries stored in a single conflict report.
// If more are found, the report will note how many were omitted.
static constexpr size_t MaxReportedClosedWrites = 4;

// FThreadState tracks one thread's transactions, closed writes, and callstacks without locks.
// FSanitizer shares open-write callstacks, reported sites, and the issue count under FLock.
// Only writes within the same thread are checked for conflicts.
struct AUTORTFM_INTERNAL FSanitizer
{
	using FCallstackTree = TCallstackTree<FOSAllocator>;
	using TClosedWriteTree = TIntervalTree<FCallstackTree::FHandle, FOSAllocator>;

	struct FConflictingWrite
	{
		struct FClosedWriteEntry
		{
			FInterval Interval;
			FCallstackTree::FCallstack Callstack;
		};

		autortfm_log_severity Severity;
		void* Ptr;
		size_t Size;
		FCallstackTree::FCallstack OpenWriteCallstack;
		FClosedWriteEntry ClosedWrites[MaxReportedClosedWrites];
		size_t NumClosedWrites = 0;    // entries stored in ClosedWrites[]
		size_t TotalClosedWrites = 0;  // total found (may exceed MaxReportedClosedWrites)

		// Report the conflicting write, aborting the application if severity is autortfm_log_fatal.
		// As logging the conflicting write may call back into autortfm_sanitizer_open_write(), this
		// must be called without the FSanitizer lock held.
		void Report() const;
	};

	struct FLock;
	struct FThreadState;

	static std::atomic<Sanitizer::EMode> Mode;
	static std::atomic<size_t> NumTransactionsRunning;
	static std::atomic<bool> bRecordClosedWriteCallstacks;

	DISABLE_SANITIZER_INSTRUMENTATION static void Initialize();
	DISABLE_SANITIZER_INSTRUMENTATION static void Shutdown();

	// Returns this thread's state, or null before its first transaction or after cleanup.
	DISABLE_SANITIZER_INSTRUMENTATION static FThreadState* GetThreadState();

	// Creates this thread's state on first use. Returns null after cleanup; later transactions are not sanitized.
	DISABLE_SANITIZER_INSTRUMENTATION static FThreadState* GetOrCreateThreadState();

	// Destroys this thread's state at thread exit, or at Shutdown() for the main thread.
	DISABLE_SANITIZER_INSTRUMENTATION static void DestroyThreadState();

	DISABLE_SANITIZER_INSTRUMENTATION size_t NumberOfIssuesFound() const;

private:
	static FSanitizer* Instance;

	FCallstackTree OpenWriteCallstacks;
	std::unordered_set<FCallstackTree::FHandle> ReportedCallstacks;
	size_t NumIssues = 0;
};

FSanitizer* FSanitizer::Instance = nullptr;
std::atomic<Sanitizer::EMode> FSanitizer::Mode{EMode::Error};
std::atomic<size_t> FSanitizer::NumTransactionsRunning{0};
std::atomic<bool> FSanitizer::bRecordClosedWriteCallstacks{true};

// Captures the calling thread's callstack, trims the frames below ProgramCounter, and stores it in Tree.
DISABLE_SANITIZER_INSTRUMENTATION static FSanitizer::FCallstackTree::FHandle GetCallstackHandle(
	FSanitizer::FCallstackTree& Tree, void* ProgramCounter)
{
	static constexpr size_t MaxCallstack = 128;
	autortfm_callstack_frame Callstack[MaxCallstack];
	size_t const NumCaptured = GExternAPI.CaptureCallstack(MaxCallstack, Callstack);

	// Attempt to trim off callstack frames under this function.
	size_t FramesToSkip = 0;
	for (size_t I = 0, N = std::min(NumCaptured, static_cast<size_t>(8)); I < N; I++)
	{
		if (reinterpret_cast<autortfm_callstack_frame>(ProgramCounter) == Callstack[I])
		{
			FramesToSkip += I;
			break;
		}
	}

	if (NumCaptured <= FramesToSkip)
	{
		return FSanitizer::FCallstackTree::InvalidHandle;
	}

	return Tree.Add(NumCaptured - FramesToSkip, Callstack + FramesToSkip);
}

struct AUTORTFM_INTERNAL FSanitizer::FThreadState
{
	DISABLE_SANITIZER_INSTRUMENTATION ~FThreadState()
	{
		AUTORTFM_ASSERT(CurrentTransaction == nullptr);
	}

	DISABLE_SANITIZER_INSTRUMENTATION bool IsTransacting() const
	{
		return CurrentTransaction != nullptr;
	}

	DISABLE_SANITIZER_INSTRUMENTATION FDisableHandle DisableTransaction();
	DISABLE_SANITIZER_INSTRUMENTATION void ReenableTransaction(FDisableHandle);

	DISABLE_SANITIZER_INSTRUMENTATION void StartTransaction(TransactionID ID, FStackRange StackRange);
	DISABLE_SANITIZER_INSTRUMENTATION void CommitTransaction(TransactionID ID);
	DISABLE_SANITIZER_INSTRUMENTATION void AbortTransaction(TransactionID ID);

	[[nodiscard]] DISABLE_SANITIZER_INSTRUMENTATION FConflictingWrite* OpenWrite(void* Ptr, size_t Size, void* ProgramCounter);
	DISABLE_SANITIZER_INSTRUMENTATION void ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter);

private:
	struct FTransaction
	{
		DISABLE_SANITIZER_INSTRUMENTATION FDisableHandle DisableHandle() const
		{
			return reinterpret_cast<void*>(static_cast<uintptr_t>(ID));
		}

		TransactionID const ID;
		FTransaction* const Parent;
		FStackRange const StackRange;
		size_t DisableCount = 0;
		TClosedWriteTree ClosedWrites;
	};

	DISABLE_SANITIZER_INSTRUMENTATION void PopTransaction(TransactionID ID);

	FTransaction* CurrentTransaction = nullptr;
	FCallstackTree ClosedWriteCallstacks;
};

struct AUTORTFM_INTERNAL FSanitizer::FLock
{
	DISABLE_SANITIZER_INSTRUMENTATION FLock()
	{
		if (HasThreadLocalStorage() && !bLockedOnThisThread)
		{
			Mutex.lock();
			bLockedOnThisThread = true;
			Sanitizer = FSanitizer::Instance;
			bHoldsLock = true;
		}
	}

	DISABLE_SANITIZER_INSTRUMENTATION ~FLock()
	{
		if (bHoldsLock)
		{
			AUTORTFM_ASSERT_DEBUG(bLockedOnThisThread);
			bLockedOnThisThread = false;
			Mutex.unlock();
		}
	}

	DISABLE_SANITIZER_INSTRUMENTATION operator bool() const
	{
		return Sanitizer;
	}

	DISABLE_SANITIZER_INSTRUMENTATION FSanitizer* operator->() const
	{
		return Sanitizer;
	}

private:
	FLock(const FLock&) = delete;
	FLock(FLock&&) = delete;
	const FLock& operator=(const FLock&) = delete;
	FLock&& operator=(FLock&&) = delete;

#if USING_INSTRUMENTATION
	using FMutex = FUninstrumentedSpinLock;
#else
	using FMutex = std::mutex;
#endif

	static FMutex Mutex;
	static thread_local bool bLockedOnThisThread;

	FSanitizer* Sanitizer = nullptr;
	bool bHoldsLock = false;
};

FSanitizer::FLock::FMutex FSanitizer::FLock::Mutex;
thread_local bool FSanitizer::FLock::bLockedOnThisThread = false;

namespace
{

thread_local FSanitizer::FThreadState* GThreadState = nullptr;

// Prevents transactions during thread exit from recreating the state.
thread_local bool GThreadStateDestroyed = false;

// True while this thread is inside a sanitizer entry point.
thread_local bool GInSanitizer = false;

// Makes sanitizer entry points that are reached from inside the sanitizer do nothing.
//
// With -EnableInstrumentation, EpicTSAN instruments the sanitizer's own helpers (TIntervalTree,
// New<>/Delete<>) and its entry/exit hooks call BeginDisable()/EndDisable(), so the sanitizer is
// re-entered part way through updating its state: for example after Delete<> has freed a transaction
// but before the caller has stopped referring to it. The per-thread state has no lock, so this guard
// is what keeps those nested calls from touching it.
struct FReentrancyGuard
{
	DISABLE_SANITIZER_INSTRUMENTATION FReentrancyGuard()
		: bEntered(HasThreadLocalStorage() && !GInSanitizer)
	{
		if (bEntered)
		{
			GInSanitizer = true;
		}
	}

	DISABLE_SANITIZER_INSTRUMENTATION ~FReentrancyGuard()
	{
		if (bEntered)
		{
			GInSanitizer = false;
		}
	}

	// Returns false if TLS is unavailable or this thread was already inside the sanitizer.
	DISABLE_SANITIZER_INSTRUMENTATION explicit operator bool() const
	{
		return bEntered;
	}

	FReentrancyGuard(const FReentrancyGuard&) = delete;
	FReentrancyGuard& operator=(const FReentrancyGuard&) = delete;

private:
	const bool bEntered;
};

// Constructed after the transaction nest, so it destroys sanitizer state before the nest.
// Transactions from later thread-local destructors are not sanitized.
struct FThreadStateExitGuard
{
	DISABLE_SANITIZER_INSTRUMENTATION ~FThreadStateExitGuard()
	{
		FSanitizer::DestroyThreadState();
	}
};

}  // namespace

void FSanitizer::Initialize()
{
	Instance = New<FOSAllocator, FSanitizer>();
}

void FSanitizer::Shutdown()
{
	// Clean up the main thread. Other threads clean up at thread exit.
	DestroyThreadState();
	Delete<FOSAllocator>(Instance);
	Instance = nullptr;
}

FSanitizer::FThreadState* FSanitizer::GetThreadState()
{
#if AUTORTFM_PLATFORM_WINDOWS
	// ARM64 can speculate a non-volatile TLS load past the branch around the compiler barrier.
	return HasThreadLocalStorage() ? static_cast<FThreadState* volatile&>(GThreadState) : nullptr;
#else
	return GThreadState;
#endif
}

FSanitizer::FThreadState* FSanitizer::GetOrCreateThreadState()
{
	if (!HasThreadLocalStorage())
	{
		return nullptr;
	}
	if (GThreadState)
	{
		return GThreadState;
	}
	if (GThreadStateDestroyed)
	{
		return nullptr;
	}

	thread_local FThreadStateExitGuard ExitGuard;
	(void)ExitGuard;

	GThreadState = New<FOSAllocator, FThreadState>();
	return GThreadState;
}

void FSanitizer::DestroyThreadState()
{
	if (!HasThreadLocalStorage())
	{
		return;
	}
	if (FThreadState* const State = GThreadState)
	{
		GThreadState = nullptr;
		Delete<FOSAllocator>(State);
	}
	GThreadStateDestroyed = true;
}

size_t FSanitizer::NumberOfIssuesFound() const
{
	return NumIssues;
}

FDisableHandle FSanitizer::FThreadState::DisableTransaction()
{
	if (CurrentTransaction)
	{
		CurrentTransaction->DisableCount++;
	}
	return CurrentTransaction ? CurrentTransaction->DisableHandle() : nullptr;
}

void FSanitizer::FThreadState::ReenableTransaction(FDisableHandle Handle)
{
	for (FTransaction* Transaction = CurrentTransaction; Transaction; Transaction = Transaction->Parent)
	{
		if (Handle == Transaction->DisableHandle())
		{
			AUTORTFM_ASSERT(Transaction->DisableCount > 0);
			Transaction->DisableCount--;
			break;
		}
	}
}

void FSanitizer::FThreadState::StartTransaction(TransactionID ID, FStackRange StackRange)
{
	size_t DisableCount = CurrentTransaction ? CurrentTransaction->DisableCount : 0;
	CurrentTransaction = New<FOSAllocator, FTransaction>(ID, CurrentTransaction, StackRange, DisableCount);
	NumTransactionsRunning.fetch_add(1, std::memory_order_relaxed);
}

void FSanitizer::FThreadState::CommitTransaction(TransactionID ID)
{
	FTransaction* const Transaction = CurrentTransaction;
	AUTORTFM_ASSERT(Transaction && Transaction->ID == ID);

	if (FTransaction* const Parent = Transaction->Parent)
	{
		for (TClosedWriteTree::FIntervalAndData Entry : Transaction->ClosedWrites)
		{
			const void* Address = reinterpret_cast<void*>(Entry.Interval.Start);
			if (!IsOnStack(Parent->StackRange, Address))
			{
				Parent->ClosedWrites.Insert(Address, Entry.Interval.Size(), Entry.Data);
			}
		}
	}

	PopTransaction(ID);
}

void FSanitizer::FThreadState::AbortTransaction(TransactionID ID)
{
	PopTransaction(ID);
}

[[nodiscard]] FSanitizer::FConflictingWrite* FSanitizer::FThreadState::OpenWrite(void* Ptr, size_t Size, void* ProgramCounter)
{
	if (!CurrentTransaction || CurrentTransaction->DisableCount)
	{
		return nullptr;
	}

	// Fast check: does any closed write overlap the open write range?
	// This avoids constructing FClosedWriteEntry on the stack for the common no-collision case.
	bool bHasOverlap = false;
	for (FTransaction* Transaction = CurrentTransaction; Transaction && !bHasOverlap; Transaction = Transaction->Parent)
	{
		bHasOverlap = Transaction->ClosedWrites.Overlaps(Ptr, Size);
	}

	if (AUTORTFM_LIKELY(!bHasOverlap))
	{
		return nullptr;
	}

	// Collision found - gather all closed writes that overlap the open write range.
	size_t NumClosedWrites = 0;
	size_t TotalClosedWrites = 0;
	FConflictingWrite::FClosedWriteEntry ClosedWrites[MaxReportedClosedWrites];

	for (FTransaction* Transaction = CurrentTransaction; Transaction; Transaction = Transaction->Parent)
	{
		for (TClosedWriteTree::FIntervalAndData Entry : Transaction->ClosedWrites.Get(Ptr, Size))
		{
			if (NumClosedWrites < MaxReportedClosedWrites)
			{
				ClosedWrites[NumClosedWrites] = {Entry.Interval, ClosedWriteCallstacks.Get(Entry.Data)};
				NumClosedWrites++;
			}
			TotalClosedWrites++;
		}
	}

	const autortfm_log_severity Severity =
		(UninstrumentedLoad(Mode) == Sanitizer::EMode::Error) ? autortfm_log_error : autortfm_log_warn;

	// Lock shared report data.
	FLock Sanitizer;
	if (!Sanitizer)
	{
		return nullptr;  // Not initialized, or already shut down.
	}

	FCallstackTree::FHandle const OpenHandle = GetCallstackHandle(Sanitizer->OpenWriteCallstacks, ProgramCounter);

	// An invalid handle has no origin to compare: deduplicating InvalidHandle would
	// silently hide unrelated collisions (including different callers of one open helper).
	if (Severity == autortfm_log_warn && OpenHandle != FCallstackTree::InvalidHandle)
	{
		if (!Sanitizer->ReportedCallstacks.emplace(OpenHandle).second)
		{
			return nullptr;  // Already reported for this open write site
		}
	}

	Sanitizer->NumIssues++;

	FConflictingWrite* Result = New<FOSAllocator, FConflictingWrite>();
	Result->Severity = Severity;
	Result->Ptr = Ptr;
	Result->Size = Size;
	Result->OpenWriteCallstack = Sanitizer->OpenWriteCallstacks.Get(OpenHandle);
	Result->NumClosedWrites = NumClosedWrites;
	Result->TotalClosedWrites = TotalClosedWrites;
	for (size_t I = 0; I < NumClosedWrites; I++)
	{
		Result->ClosedWrites[I] = ClosedWrites[I];
	}
	return Result;
}

void FSanitizer::FThreadState::ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter)
{
	FTransaction* const Transaction = CurrentTransaction;
	AUTORTFM_ASSERT(Transaction && Transaction->ID == ID);

	FCallstackTree::FHandle CallstackHandle = FCallstackTree::InvalidHandle;
	if (UninstrumentedLoad(bRecordClosedWriteCallstacks))
	{
		CallstackHandle = GetCallstackHandle(ClosedWriteCallstacks, ProgramCounter);
	}
	Transaction->ClosedWrites.Insert(Ptr, Size, CallstackHandle);
}

void FSanitizer::FThreadState::PopTransaction(TransactionID ID)
{
	AUTORTFM_ASSERT(CurrentTransaction && ID == CurrentTransaction->ID);
	// Unlinked before it is freed, so nothing reached from Delete<> can see the freed transaction.
	FTransaction* const Transaction = CurrentTransaction;
	CurrentTransaction = Transaction->Parent;
	Delete<FOSAllocator>(Transaction);
	NumTransactionsRunning.fetch_sub(1, std::memory_order_relaxed);
}

void FSanitizer::FConflictingWrite::Report() const
{
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");
	AUTORTFM_LOG_AT_SEVERITY(
		Severity, "********************************************************************************************");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: 0x%zu bytes at %p was modified in the closed and now the open.", Size, Ptr);
	AUTORTFM_LOG_AT_SEVERITY(Severity, "This may lead to memory corruption if the transaction is aborted.");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");

	if (TotalClosedWrites == 0)
	{
		if (!bRecordClosedWriteCallstacks)
		{
			AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Transactional write callstack recording is not enabled.");
			AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Enable to see callstack of the last closed write.");
		}
	}
	else if (TotalClosedWrites == 1)
	{
		// Single closed write - use the familiar format.
		const FClosedWriteEntry& Entry = ClosedWrites[0];
		if (!Entry.Callstack.IsEmpty())
		{
			AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: The last transactional write to this address was at:");
			GExternAPI.LogCallstack(Severity, Entry.Callstack.Num(), &Entry.Callstack.Front());
			AUTORTFM_LOG_AT_SEVERITY(Severity, "");
		}
		else if (!bRecordClosedWriteCallstacks)
		{
			AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Transactional write callstack recording is not enabled.");
			AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Enable to see callstack of the last closed write.");
		}
	}
	else
	{
		// Multiple closed writes - numbered list.
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: %zu conflicting transactional write(s):", TotalClosedWrites);
		for (size_t I = 0; I < NumClosedWrites; I++)
		{
			const FClosedWriteEntry& Entry = ClosedWrites[I];
			AUTORTFM_LOG_AT_SEVERITY(Severity, "");
			AUTORTFM_LOG_AT_SEVERITY(
				Severity, "  [%zu] 0x%zx bytes at %p:", I + 1, Entry.Interval.Size(), reinterpret_cast<void*>(Entry.Interval.Start));
			if (!Entry.Callstack.IsEmpty())
			{
				GExternAPI.LogCallstack(Severity, Entry.Callstack.Num(), &Entry.Callstack.Front());
			}
			else if (!bRecordClosedWriteCallstacks)
			{
				AUTORTFM_LOG_AT_SEVERITY(Severity, "  <callstack recording not enabled>");
			}
		}
		if (TotalClosedWrites > MaxReportedClosedWrites)
		{
			AUTORTFM_LOG_AT_SEVERITY(Severity, "");
			AUTORTFM_LOG_AT_SEVERITY(
				Severity, "  ... and %zu more conflicting write(s).", TotalClosedWrites - MaxReportedClosedWrites);
		}
		AUTORTFM_LOG_AT_SEVERITY(Severity, "");
	}

	AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: The open write was at:");
	if (!OpenWriteCallstack.IsEmpty())
	{
		GExternAPI.LogCallstack(Severity, OpenWriteCallstack.Num(), &OpenWriteCallstack.Front());
	}
	else
	{
		AUTORTFM_LOG_AT_SEVERITY(Severity, "<no callstack>");
	}
	AUTORTFM_LOG_AT_SEVERITY(
		Severity, "********************************************************************************************");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");

	if (Mode == Sanitizer::EMode::Error)
	{
		AUTORTFM_FATAL("<AutoRTFMSan fatal error>");
	}
}

////////////////////////////////////////////////////////////////////////////////
// Private interface
////////////////////////////////////////////////////////////////////////////////
DISABLE_SANITIZER_INSTRUMENTATION void Initialize()
{
	FSanitizer::Initialize();
}

DISABLE_SANITIZER_INSTRUMENTATION void Shutdown()
{
	FSanitizer::Shutdown();
}

DISABLE_SANITIZER_INSTRUMENTATION size_t NumberOfIssuesFound()
{
	FSanitizer::FLock Sanitizer;
	return Sanitizer ? Sanitizer->NumberOfIssuesFound() : 0;
}

DISABLE_SANITIZER_INSTRUMENTATION void StartTransaction(TransactionID ID, FStackRange StackRange)
{
	FReentrancyGuard Guard;
	if (!Guard)
	{
		return;
	}
	if (FSanitizer::FThreadState* const Thread = FSanitizer::GetOrCreateThreadState())
	{
		Thread->StartTransaction(ID, StackRange);
	}
}

DISABLE_SANITIZER_INSTRUMENTATION void CommitTransaction(TransactionID ID)
{
	FReentrancyGuard Guard;
	if (!Guard)
	{
		return;
	}
	if (FSanitizer::FThreadState* const Thread = FSanitizer::GetThreadState())
	{
		Thread->CommitTransaction(ID);
	}
}

DISABLE_SANITIZER_INSTRUMENTATION void AbortTransaction(TransactionID ID)
{
	FReentrancyGuard Guard;
	if (!Guard)
	{
		return;
	}
	if (FSanitizer::FThreadState* const Thread = FSanitizer::GetThreadState())
	{
		Thread->AbortTransaction(ID);
	}
}

DISABLE_SANITIZER_INSTRUMENTATION void ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter)
{
	FReentrancyGuard Guard;
	if (!Guard)
	{
		return;
	}
	if (FSanitizer::FThreadState* const Thread = FSanitizer::GetThreadState())
	{
		Thread->ClosedWrite(ID, Ptr, Size, ProgramCounter);
	}
}

////////////////////////////////////////////////////////////////////////////////
// Compiler Interface
////////////////////////////////////////////////////////////////////////////////
extern "C" AUTORTFM_INTERNAL UE_AUTORTFM_FORCENOINLINE UE_AUTORTFM_API DISABLE_SANITIZER_INSTRUMENTATION void
autortfm_sanitizer_open_write(void* Ptr, size_t Size) noexcept
{
	// Check writes only when this thread is transacting and the sanitizer is enabled.
	FSanitizer::FThreadState* const Thread = FSanitizer::GetThreadState();
	if (Thread && Thread->IsTransacting() && UninstrumentedLoad(FSanitizer::Mode) != EMode::Disabled)
	{
		FSanitizer::FConflictingWrite* Err = nullptr;
		{
			FReentrancyGuard Guard;
			if (!Guard)
			{
				return;  // The sanitizer's own writes are not checked.
			}
			Err = Thread->OpenWrite(Ptr, Size, __builtin_return_address(0));
		}
		if (Err)
		{
			// Must be called outside of the sanitizer lock.
			Err->Report();
			Delete<FOSAllocator>(Err);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
// Public API
////////////////////////////////////////////////////////////////////////////////
DISABLE_SANITIZER_INSTRUMENTATION EMode GetMode()
{
	return FSanitizer::Mode;
}

DISABLE_SANITIZER_INSTRUMENTATION void SetMode(EMode NewMode)
{
	if (FSanitizer::Mode != NewMode)
	{
		FSanitizer::Mode = NewMode;
		if (GExternAPI.OnSanitizerModeChanged)
		{
			GExternAPI.OnSanitizerModeChanged();
		}
	}
}

DISABLE_SANITIZER_INSTRUMENTATION bool RecordClosedWriteCallstacks()
{
	return FSanitizer::bRecordClosedWriteCallstacks;
}

DISABLE_SANITIZER_INSTRUMENTATION void SetRecordClosedWriteCallstacks(bool bEnable)
{
	if (FSanitizer::bRecordClosedWriteCallstacks != bEnable)
	{
		FSanitizer::bRecordClosedWriteCallstacks = bEnable;
		if (GExternAPI.OnSanitizerRecordClosedWriteCallstacksChanged)
		{
			GExternAPI.OnSanitizerRecordClosedWriteCallstacksChanged();
		}
	}
}

DISABLE_SANITIZER_INSTRUMENTATION FDisableHandle BeginDisable()
{
	FSanitizer::FThreadState* const Thread = FSanitizer::GetThreadState();
	if (Thread && Thread->IsTransacting() && UninstrumentedLoad(FSanitizer::Mode) != EMode::Disabled)
	{
		// Inside the sanitizer this returns a null handle, so the matching EndDisable() does nothing too.
		FReentrancyGuard Guard;
		if (Guard)
		{
			return Thread->DisableTransaction();
		}
	}
	return nullptr;
}

DISABLE_SANITIZER_INSTRUMENTATION void EndDisable(FDisableHandle Handle)
{
	if (!Handle)
	{
		return;
	}

	FReentrancyGuard Guard;
	if (Guard)
	{
		if (FSanitizer::FThreadState* const Thread = FSanitizer::GetThreadState())
		{
			Thread->ReenableTransaction(Handle);
		}
	}
}

DISABLE_SANITIZER_INSTRUMENTATION bool AnyTransactionsInFlight()
{
	return UninstrumentedLoad(FSanitizer::NumTransactionsRunning) > 0;
}

}  // namespace AutoRTFM::Sanitizer

#undef DISABLE_SANITIZER_INSTRUMENTATION

#endif  // AUTORTFM_SANITIZER

#endif  // UE_AUTORTFM
