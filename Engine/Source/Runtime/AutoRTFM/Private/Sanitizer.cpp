// Copyright Epic Games, Inc. All Rights Reserved.

#if defined(__AUTORTFM) && __AUTORTFM

#include "Sanitizer.h"

#if AUTORTFM_SANITIZER

#include "AutoRTFM.h"
#include "AutoRTFM/CAPI.h"
#include "CallstackTree.h"
#include "ExternAPI.h"
#include "IntervalTree.h"
#include "StackRange.h"
#include "Utils.h"

#include <memory>
#include <mutex>

namespace AutoRTFM::Sanitizer
{

struct AUTORTFM_DISABLE_NO_SANITIZE FOSAllocator
{
	static void* Allocate(size_t Size, size_t Alignment)
	{
		void* Ptr = malloc(Size);
		AUTORTFM_ASSERT(Ptr);
		AUTORTFM_ASSERT((reinterpret_cast<uintptr_t>(Ptr) & (Alignment - 1)) == 0);
		return Ptr;
	}

	static void* Reallocate(void* Pointer, size_t Size, size_t Alignment, [[maybe_unused]] size_t PreviousSize)
	{
		void* Ptr = realloc(Pointer, Size);
		AUTORTFM_ASSERT(Ptr);
		AUTORTFM_ASSERT((reinterpret_cast<uintptr_t>(Ptr) & (Alignment - 1)) == 0);
		return Ptr;
	}

	static void* AllocateZeroed(size_t Size, size_t Alignment)
	{
		void* Ptr = calloc(1, Size);
		AUTORTFM_ASSERT(Ptr);
		AUTORTFM_ASSERT((reinterpret_cast<uintptr_t>(Ptr) & (Alignment - 1)) == 0);
		return Ptr;
	}

	static void Free(void* Ptr, [[maybe_unused]] size_t Size)
	{
		free(Ptr);
	}

	// Deleter that can be used as the default destruction policy of std::unique_ptr.
	struct FDeleter
	{
		template <typename T>
		void operator()(T* Ptr) const
		{
			Delete<FOSAllocator>(Ptr);
		}
	};
};
static_assert(Allocator<FOSAllocator>);

struct AUTORTFM_DISABLE_NO_SANITIZE FSanitizer
{
	using FCallstackTree = TCallstackTree<FOSAllocator>;

	struct FConflictingWrite
	{
		using FPtr = std::unique_ptr<FConflictingWrite, FOSAllocator::FDeleter>;

		autortfm_log_severity const Severity;
		void* const Ptr;
		size_t const Size;
		FCallstackTree::FCallstack const OpenWriteCallstack;
		FCallstackTree::FCallstack const ClosedWriteCallstack;

		// Report the conflicting write, aborting the application if severity is autortfm_log_fatal.
		// As logging the conflicting write may call back into autortfm_sanitizer_open_write(), this
		// must be called without the FSanitizer lock held.
		void Report() const;
	};

	struct FLock;

	static std::atomic<Sanitizer::EMode> Mode;
	static std::atomic<size_t> NumTransactionsRunning;
	static std::atomic<bool> bRecordClosedWriteCallstacks;

	static void Initialize();
	static void Shutdown();

	void DisableTransaction();
	void ReenableTransaction();

	size_t NumberOfIssuesFound() const;

	void StartTransaction(TransactionID ID, FStackRange StackRange);
	void CommitTransaction(TransactionID ID);
	void AbortTransaction(TransactionID ID);

	[[nodiscard]] FConflictingWrite::FPtr OpenWrite(void* Ptr, size_t Size, void* ProgramCounter);
	void ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter);

private:
	using TClosedWriteTree = TIntervalTree<FCallstackTree::FHandle, FOSAllocator>;

	struct AUTORTFM_DISABLE_NO_SANITIZE FTransaction
	{
		TransactionID const ID;
		FTransaction* const Parent;
		FStackRange const StackRange;
		size_t DisableCount = 0;
		TClosedWriteTree ClosedWrites;
	};

	struct FCallstackPair
	{
		FCallstackTree::FHandle Open;
		FCallstackTree::FHandle Closed;

		struct FHasher
		{
			size_t operator()(FCallstackPair Pair) const
			{
				return (static_cast<size_t>(Pair.Open) << 32) | static_cast<size_t>(Pair.Closed);
			}
		};
		bool operator==(const FCallstackPair&) const = default;
	};

	static FSanitizer* Instance;

	void PopTransaction(TransactionID ID);

	FCallstackTree::FHandle GetCallstackHandle(void* ProgramCounter);

	FTransaction* CurrentTransaction = nullptr;
	FCallstackTree CallstackTree;
	std::unordered_set<FCallstackPair, FCallstackPair::FHasher> ReportedCallstacks;
	size_t NumIssues = 0;
};

FSanitizer* FSanitizer::Instance = nullptr;
std::atomic<Sanitizer::EMode> FSanitizer::Mode{EMode::Error};
std::atomic<size_t> FSanitizer::NumTransactionsRunning{0};
std::atomic<bool> FSanitizer::bRecordClosedWriteCallstacks{false};

struct AUTORTFM_DISABLE_NO_SANITIZE FSanitizer::FLock
{
	FLock()
	{
		if (!bLockedOnThisThread)
		{
			Mutex.lock();
			bLockedOnThisThread = true;
			Sanitizer = FSanitizer::Instance;
			bHoldsLock = true;
		}
	}

	~FLock()
	{
		if (bHoldsLock)
		{
			AUTORTFM_ASSERT_DEBUG(bLockedOnThisThread);
			bLockedOnThisThread = false;
			Mutex.unlock();
		}
	}

	operator bool() const
	{
		return Sanitizer;
	}

	FSanitizer* operator->() const
	{
		return Sanitizer;
	}

private:
	FLock(const FLock&) = delete;
	FLock(FLock&&) = delete;
	const FLock& operator=(const FLock&) = delete;
	FLock&& operator=(FLock&&) = delete;

	static std::mutex Mutex;
	static thread_local bool bLockedOnThisThread;

	FSanitizer* Sanitizer = nullptr;
	bool bHoldsLock = false;
};

std::mutex FSanitizer::FLock::Mutex;
thread_local bool FSanitizer::FLock::bLockedOnThisThread = false;

void FSanitizer::Initialize()
{
	Instance = New<FOSAllocator, FSanitizer>();
}

void FSanitizer::Shutdown()
{
	Delete<FOSAllocator>(Instance);
	Instance = nullptr;
}

void FSanitizer::DisableTransaction()
{
	if (FTransaction* Transaction = CurrentTransaction)
	{
		Transaction->DisableCount++;
	}
}

void FSanitizer::ReenableTransaction()
{
	if (FTransaction* Transaction = CurrentTransaction)
	{
		AUTORTFM_ASSERT(Transaction->DisableCount > 0);
		Transaction->DisableCount--;
	}
}

size_t FSanitizer::NumberOfIssuesFound() const
{
	return NumIssues;
}

void FSanitizer::StartTransaction(TransactionID ID, FStackRange StackRange)
{
	size_t DisableCount = CurrentTransaction ? CurrentTransaction->DisableCount : 0;
	CurrentTransaction = New<FOSAllocator, FTransaction>(ID, CurrentTransaction, StackRange, DisableCount);
	NumTransactionsRunning++;
}

void FSanitizer::CommitTransaction(TransactionID ID)
{
	FTransaction* const Transaction = CurrentTransaction;

	if (FTransaction* const Parent = Transaction->Parent)
	{
		for (TClosedWriteTree::FIntervalAndData Entry : Transaction->ClosedWrites)
		{
			const void* Address = reinterpret_cast<void*>(Entry.Interval.Start);
			if (!Parent->StackRange.Contains(Address))
			{
				Parent->ClosedWrites.Insert(Address, Entry.Interval.Size(), Entry.Data);
			}
		}
	}

	PopTransaction(ID);
}

void FSanitizer::AbortTransaction(TransactionID ID)
{
	PopTransaction(ID);
}

[[nodiscard]] FSanitizer::FConflictingWrite::FPtr FSanitizer::OpenWrite(void* Ptr, size_t Size, void* ProgramCounter)
{
	if (!CurrentTransaction || CurrentTransaction->DisableCount)
	{
		return nullptr;
	}

	for (FTransaction* Transaction = CurrentTransaction; Transaction; Transaction = Transaction->Parent)
	{
		// TODO(SOL-8992): FIntervalTree::Contains() may incorrectly return
		// false if the queried interval starts outside of an interval added by
		// FIntervalTree::Insert() but still overlaps an inserted interval.
		// Fix this.
		if (FCallstackTree::FHandle const* const ClosedWriteCallstack = Transaction->ClosedWrites.Get(Ptr, Size);
			AUTORTFM_UNLIKELY(ClosedWriteCallstack))
		{
			autortfm_log_severity const Severity = (Mode == Sanitizer::EMode::Error) ? autortfm_log_error : autortfm_log_warn;

			FCallstackTree::FHandle const OpenWriteCallstack = GetCallstackHandle(ProgramCounter);
			if (Severity == autortfm_log_warn)
			{
				if (!ReportedCallstacks.emplace(OpenWriteCallstack, *ClosedWriteCallstack).second)
				{
					break;  // Already reported
				}
			}

			NumIssues++;

			return FConflictingWrite::FPtr(New<FOSAllocator, FConflictingWrite>(
				Severity, Ptr, Size, CallstackTree.Get(OpenWriteCallstack), CallstackTree.Get(*ClosedWriteCallstack)));
		}
	}

	return nullptr;
}

void FSanitizer::ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter)
{
	FTransaction* const Transaction = CurrentTransaction;
	AUTORTFM_ASSERT(Transaction->ID == ID);

	FCallstackTree::FHandle const CallstackHandle =
		bRecordClosedWriteCallstacks ? GetCallstackHandle(ProgramCounter) : FCallstackTree::InvalidHandle;
	Transaction->ClosedWrites.Insert(Ptr, Size, CallstackHandle);
}

void FSanitizer::PopTransaction(TransactionID ID)
{
	AUTORTFM_ASSERT(ID == CurrentTransaction->ID);
	FTransaction* const Parent = CurrentTransaction->Parent;
	Delete<FOSAllocator>(CurrentTransaction);
	CurrentTransaction = Parent;
	--NumTransactionsRunning;
}

FSanitizer::FCallstackTree::FHandle FSanitizer::GetCallstackHandle(void* ProgramCounter)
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
		return FCallstackTree::InvalidHandle;
	}

	return CallstackTree.Add(NumCaptured - FramesToSkip, Callstack + FramesToSkip);
}

void FSanitizer::FConflictingWrite::Report() const
{
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");
	AUTORTFM_LOG_AT_SEVERITY(
		Severity, "********************************************************************************************");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: 0x%zu bytes at %p was modified in the closed and now the open.", Size, Ptr);
	AUTORTFM_LOG_AT_SEVERITY(Severity, "This may lead to memory corruption if the transaction is aborted.");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");

	if (!ClosedWriteCallstack.IsEmpty())
	{
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: The last transactional write to this address was at:");
		GExternAPI.LogCallstack(Severity, ClosedWriteCallstack.Num(), &ClosedWriteCallstack.Front());
		AUTORTFM_LOG_AT_SEVERITY(Severity, "");
	}
	else if (!bRecordClosedWriteCallstacks)
	{
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Transactional write callstack recording is not enabled.");
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Enable to see callstack of the last closed write.");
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
void Initialize()
{
	FSanitizer::Initialize();
}

void Shutdown()
{
	FSanitizer::Shutdown();
}

size_t NumberOfIssuesFound()
{
	FSanitizer::FLock Sanitizer;
	return Sanitizer->NumberOfIssuesFound();
}

void StartTransaction(TransactionID ID, FStackRange StackRange)
{
	FSanitizer::FLock Sanitizer;
	Sanitizer->StartTransaction(ID, StackRange);
}

void CommitTransaction(TransactionID ID)
{
	FSanitizer::FLock Sanitizer;
	Sanitizer->CommitTransaction(ID);
}

void AbortTransaction(TransactionID ID)
{
	FSanitizer::FLock Sanitizer;
	Sanitizer->AbortTransaction(ID);
}

void ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter)
{
	FSanitizer::FLock Sanitizer;
	Sanitizer->ClosedWrite(ID, Ptr, Size, ProgramCounter);
}

////////////////////////////////////////////////////////////////////////////////
// Compiler Interface
////////////////////////////////////////////////////////////////////////////////
extern "C" AUTORTFM_DISABLE_NO_SANITIZE UE_AUTORTFM_FORCENOINLINE UE_AUTORTFM_API void autortfm_sanitizer_open_write(
	void* Ptr, size_t Size) noexcept
{
	// Skip the cost of a mutex lock if there are no transactions running, or
	// if the sanitizer is disabled.
	if (AnyTransactionsInFlight() && FSanitizer::Mode != EMode::Disabled)
	{
		FSanitizer::FConflictingWrite::FPtr Err;
		{
			FSanitizer::FLock Sanitizer;
			if (Sanitizer)
			{
				Err = Sanitizer->OpenWrite(Ptr, Size, __builtin_return_address(0));
			}
		}
		if (Err)
		{
			// Must be called outside of the sanitizer lock.
			Err->Report();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
// Public API
////////////////////////////////////////////////////////////////////////////////
EMode GetMode()
{
	return FSanitizer::Mode;
}

void SetMode(EMode NewMode)
{
	if (FSanitizer::Mode != NewMode)
	{
		FSanitizer::Mode = NewMode;
		GExternAPI.OnSanitizerModeChanged();
	}
}

bool RecordClosedWriteCallstacks()
{
	return FSanitizer::bRecordClosedWriteCallstacks;
}

void SetRecordClosedWriteCallstacks(bool bEnable)
{
	if (FSanitizer::bRecordClosedWriteCallstacks != bEnable)
	{
		FSanitizer::bRecordClosedWriteCallstacks = bEnable;
		GExternAPI.OnSanitizerRecordClosedWriteCallstacksChanged();
	}
}

void BeginDisable()
{
	FSanitizer::FLock Sanitizer;
	Sanitizer->DisableTransaction();
}

void EndDisable()
{
	FSanitizer::FLock Sanitizer;
	Sanitizer->ReenableTransaction();
}

bool AnyTransactionsInFlight()
{
	return FSanitizer::NumTransactionsRunning > 0;
}

}  // namespace AutoRTFM::Sanitizer

#endif  // AUTORTFM_SANITIZER

#endif  // defined(__AUTORTFM) && __AUTORTFM
