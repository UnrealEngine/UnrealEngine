// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "Transaction.h"
#include "TransactionInlines.h"

#include "CallNestInlines.h"
#include "ContextInlines.h"
#include "ContextStatus.h"
#include "HitSet.h"
#include "Utils.h"

#if PLATFORM_WINDOWS
#include "WindowsHeader.h"
#endif

#include <cstdarg>
#include <cstddef>
#include <cstdint>

namespace AutoRTFM
{

void FTransaction::Resurrect(FContext* const InContext)
{
	AUTORTFM_ASSERT(Context == InContext)
	Parent = nullptr;
	StatDepth = 1;
	WriteLogSnapshot = {};
	CurrentMemoryValidationLevel = EMemoryValidationLevel::Disabled;
	CurrentOpenReturnAddress = nullptr;
	CurrentState = EState::Uninitialized;
	bIsStackScoped = false;
	bIsInAllocateFn = false;
}

void FTransaction::Suppress()
{
	CurrentState = EState::Done;
	Reset();
}

FTransaction** FTransaction::GetIntrusiveAddress()
{
	return &Parent;
}

FTransaction::FTransaction(FContext* InContext)
    : Context(InContext)
	, CommitTasks(Context->GetTaskPool())
	, PreAbortTasks(Context->GetTaskPool())
	, AbortTasks(Context->GetTaskPool())
{
	Resurrect(Context);
}

FTransaction::~FTransaction()
{
	Suppress();
}

void FTransaction::Initialize(FTransaction* InParent, bool bInIsStackScoped, FStackRange InStackRange)
{
	AUTORTFM_ASSERT(CurrentState == EState::Uninitialized);

	Parent = InParent;
	bIsStackScoped = bInIsStackScoped;
	StackRange = InStackRange;

	if (Parent)
	{
		// For stats, record the nested depth of the transaction.
		StatDepth = Parent->StatDepth + 1;
	}
	else
	{
		// Root-level transactions require a completion task list.
		CompletionTasks.emplace(Context->GetTaskPool());
	}

	Stats.Collect<EStatsKind::AverageTransactionDepth>(StatDepth);
	Stats.Collect<EStatsKind::MaximumTransactionDepth>(StatDepth);
}

void FTransaction::Reset()
{
	AUTORTFM_ASSERT(IsDone());

	CommitTasks.Reset();
	PreAbortTasks.Reset();
	AbortTasks.Reset();
	if (CompletionTasks != std::nullopt)
	{
		CompletionTasks->Reset();
		CompletionTasks = std::nullopt;
	}

	HitSet.Reset();
	NewMemoryTracker.Reset();
	WriteLog.Reset();
	CurrentMemoryValidationLevel = EMemoryValidationLevel::Disabled;

	// Reset to the initial state.
	CurrentState = EState::Uninitialized;

	DeferredPopOnCommitHandlers.Reset();
	DeferredPopOnAbortHandlers.Reset();
	DeferredPopAllOnCommitHandlers.Reset();
	DeferredPopAllOnAbortHandlers.Reset();

	AUTORTFM_SANITIZER_ONLY(ClosedWrites.Reset());

	AUTORTFM_ASSERT(IsFresh());
}

bool FTransaction::IsFresh() const
{
    return HitSet.IsEmpty()
        && NewMemoryTracker.IsEmpty()
        && WriteLog.IsEmpty()
        && CommitTasks.IsEmpty()
        && PreAbortTasks.IsEmpty()
        && AbortTasks.IsEmpty()
		&& (CompletionTasks == std::nullopt || CompletionTasks->IsEmpty())
        && !IsDone()
		&& DeferredPopOnCommitHandlers.IsEmpty()
		&& DeferredPopOnAbortHandlers.IsEmpty()
		&& DeferredPopAllOnCommitHandlers.IsEmpty()
		&& DeferredPopAllOnAbortHandlers.IsEmpty()
#if AUTORTFM_SANITIZER
		&& ClosedWrites.IsEmpty()
#endif
		;
}

void FTransaction::AbortWithoutThrowing()
{
	AUTORTFM_VERBOSE("Aborting '%hs'!", GetContextStatusName(Context->GetStatus()));

	AUTORTFM_ASSERT(Context->IsAborting());

	Stats.Collect<EStatsKind::Abort>();
	CollectStats();

	// Ensure that we enter the done state before applying the commit, as this
	// will ensure the open-memory validation is performed before the write log
	// is cleared.
	SetDone();

	const EMemoryValidationLevel MemoryValidationLevel = ForTheRuntime::GetMemoryValidationLevel();

	// Call the destructors of all the OnCommit functors before undoing the transactional memory and
	// calling the OnAbort callbacks. This is important as the callback functions may have captured
	// variables that are depending on the allocated memory.
	if (AUTORTFM_LIKELY(MemoryValidationLevel == EMemoryValidationLevel::Disabled))
	{
		CommitTasks.Reset();
	}
	else
	{
		ResetCommitTasksWithValidation();
	}

	// Call each of the pre memory rollback on-abort handlers.
	if (AUTORTFM_LIKELY(MemoryValidationLevel == EMemoryValidationLevel::Disabled))
	{
		PreAbortTasks.RemoveEachBackward([&](TTask<void()>& Task)
		{ 
			Task();
		});
	}
	else
	{
		CallAbortTasksWithValidation(PreAbortTasks);
	}

	// Revert all memory in the write-log.
	Undo();

	// Call each of the post memory rollback on-abort handlers.
	if (AUTORTFM_LIKELY(MemoryValidationLevel == EMemoryValidationLevel::Disabled))
	{
		AbortTasks.RemoveEachBackward([&](TTask<void()>& Task)
		{ 
			Task();
		});
	}
	else
	{
		CallAbortTasksWithValidation(AbortTasks);
	}

	if (IsNested())
	{
		AUTORTFM_ASSERT(Parent);
	}
	else
	{
		// Completion tasks don't use memory validation; by definition, they happen after the transaction is over.
		CompletionTasks->RemoveEachForward([&](TTask<void()>& Task)
		{ 
			Task();
		});

		AUTORTFM_ASSERT(Context->IsAborting());
	}
}


void FTransaction::ResetCommitTasksWithValidation()
{
	FOpenHashThrottler& OpenHashThrottler = Context->GetOpenHashThrottler();
	const bool bThrottlingEnabled = AutoRTFM::ForTheRuntime::GetMemoryValidationThrottlingEnabled();
	std::optional<FWriteHash> OldHash;
	CommitTasks.RemoveEachBackward([&](TTask<void()>& Task)
	{
		void* const FunctionAddress = Task.FunctionAddress();

		const bool bShouldHash = !bThrottlingEnabled || OpenHashThrottler.ShouldHashFor(FunctionAddress);
		if (bShouldHash && !OldHash)
		{
			OldHash = CalculateNestedWriteHash(FunctionAddress);
		}

		Task.Reset();

		if (bShouldHash)
		{
			const FWriteHash NewHash = CalculateNestedWriteHash(FunctionAddress);
			if (OldHash != NewHash)
			{
				OnValidatorWriteHashMismatch(ForTheRuntime::GetMemoryValidationLevel(), 
					"Memory modified in a transaction was also modified in the destructor of the on-commit handler: %s\n"
					"This may lead to memory corruption if the transaction is aborted.",
					GetFunctionDescription(FunctionAddress).c_str());
				OldHash = NewHash;
			}
		}
		else
		{
			// Task was reset without validation, so invalidate the snapshot hash.
			OldHash = std::nullopt;
		}
	});
}

void FTransaction::CallAbortTasksWithValidation(FTaskArray& Tasks)
{
	FOpenHashThrottler& OpenHashThrottler = Context->GetOpenHashThrottler();
	const bool bThrottlingEnabled = AutoRTFM::ForTheRuntime::GetMemoryValidationThrottlingEnabled();
	std::optional<FWriteHash> OldHash;
	auto MaybeValidate = [&](void* FunctionAddress, const char* Message, auto&& Fn)
	{
		const bool bShouldHash = !bThrottlingEnabled || OpenHashThrottler.ShouldHashFor(FunctionAddress);
		if (bShouldHash && !OldHash)
		{
			OldHash = CalculateNestedWriteHash(FunctionAddress);
		}
		
		Fn();

		if (bShouldHash)
		{
			const FWriteHash NewHash = CalculateNestedWriteHash(FunctionAddress);
			if (OldHash != NewHash)
			{
				OnValidatorWriteHashMismatch(ForTheRuntime::GetMemoryValidationLevel(), Message,
					GetFunctionDescription(FunctionAddress).c_str());
				OldHash = NewHash;
			}
		}
		else
		{
			// Fn() was run without validation, so invalidate the snapshot hash.
			OldHash = std::nullopt;
		}
	};

	Tasks.RemoveEachBackward([&](TTask<void()>& Task)
	{
		void* const FunctionAddress = Task.FunctionAddress();

		MaybeValidate(FunctionAddress,
			"Memory modified in a transaction was also modified in the on-abort handler: %s\n"
			"This may lead to memory corruption.",
			[&]{ Task(); });

		MaybeValidate(FunctionAddress,
			"Memory modified in a transaction was also modified in the destructor of the on-abort handler: %s\n"
			"This may lead to memory corruption if the transaction is aborted.",
			[&]{ Task.Reset(); });
	});
}

void FTransaction::AbortAndThrow()
{
    AbortWithoutThrowing();
	Context->Throw();
}

bool FTransaction::AttemptToCommit()
{
    AUTORTFM_ASSERT(Context->GetStatus() == EContextStatus::Committing);
    AUTORTFM_ASSERT(Context->GetCurrentTransaction() == this);

    Stats.Collect<EStatsKind::Commit>();
    CollectStats();

	// Ensure that we enter the done state before applying the commit, as this
	// will ensure the open-memory validation is performed before the write log
	// is cleared.
	SetDone();

    bool bResult;
    if (IsNested())
    {
        CommitNested();
        bResult = true;
    }
    else
    {
        bResult = AttemptToCommitOuterNest();
    }

    return bResult;
}

void FTransaction::Undo()
{
	AUTORTFM_VERBOSE("Undoing a transaction...");
	AUTORTFM_ASSERT(IsDone());

	for(auto Iter = WriteLog.rbegin(); Iter != WriteLog.rend(); ++Iter)
    {
		FWriteLogEntry Entry = *Iter;
		// No write records should be within the transaction's stack range.
		AUTORTFM_ENSURE(!IsOnStack(Entry.LogicalAddress));

		if ((Entry.Flags & EWriteFlags::CustomRollback) == EWriteFlags::CustomRollback)
		{
			GExternAPI.RollbackWrite(Entry.LogicalAddress, Entry.Data, Entry.Size, static_cast<autortfm_write_flags>(Entry.Flags));
		}
		else
		{
			memcpy(Entry.LogicalAddress, Entry.Data, Entry.Size);
		}
	}

	AUTORTFM_SANITIZER_ONLY(ClosedWrites.Reset());

	AUTORTFM_VERBOSE("Undone a transaction!");
}

void FTransaction::CommitNested()
{
    AUTORTFM_ASSERT(Parent);
    AUTORTFM_ASSERT(CompletionTasks == std::nullopt);

	// We need to pass our write log to our parent transaction, but with care!
	// We need to discard any writes if the memory location is on the parent
	// transaction's stack range.
	for (FWriteLogEntry Write : WriteLog)
	{
		if (Parent->IsOnStack(Write.LogicalAddress))
		{
			continue;
		}

		if (Write.Size <= FHitSet::MaxSize)
		{
			FHitSetEntry HitSetEntry{};
			HitSetEntry.Address = reinterpret_cast<uintptr_t>(Write.LogicalAddress);
			HitSetEntry.Size = static_cast<uint16_t>(Write.Size);
			HitSetEntry.Flags = static_cast<uintptr_t>(Write.Flags);

			if (Parent->HitSet.FindOrTryInsert(HitSetEntry))
			{
				continue; // Don't duplicate the write-log entry.
			}
		}

		Parent->WriteLog.Push(Write);

#if AUTORTFM_SANITIZER
		if ((Write.Flags & EWriteFlags::NoValidation) != EWriteFlags::NoValidation)
		{
			Parent->ClosedWrites.Insert(Write.LogicalAddress, Write.Size);
		}
#endif
	}

	// Similarly we need to merge the hit-sets to the parent, skipping those
	// that are on the parent transaction's stack.
	for (FHitSetEntry Entry : HitSet)
	{
		if (!Parent->IsOnStack(reinterpret_cast<void*>(Entry.Address)))
		{
			Parent->HitSet.FindOrTryInsert(Entry);
		}
	}

	// For all the deferred calls to `PopOnCommitHandler` that we couldn't
	// process (because our transaction nest didn't `PushOnCommitHandler`)
	// we need to move these to the parent now to handle them.
	for (const void* Key : DeferredPopOnCommitHandlers)
	{
		Parent->PopDeferUntilCommitHandler(Key);
	}
	DeferredPopOnCommitHandlers.Reset();

	// For all the deferred calls to `PopOnAbortHandler` that we couldn't
	// process (because our transaction nest didn't `PushOnAbortHandler`)
	// we need to move these to the parent now to handle them.
	for (const void* Key : DeferredPopOnAbortHandlers)
	{
		Parent->PopDeferUntilAbortHandler(Key);
	}
	DeferredPopOnAbortHandlers.Reset();

	// For all the calls to `PopAllOnCommitHandlers` we need to run these
	// again on parent now to handle them there too.
	for (const void* Key : DeferredPopAllOnCommitHandlers)
	{
		Parent->PopAllDeferUntilCommitHandlers(Key);
	}
	DeferredPopAllOnCommitHandlers.Reset();

	// For all the calls to `PopAllOnAbortHandlers` we need to run these
	// again on parent now to handle them there too.
	for (const void* Key : DeferredPopAllOnAbortHandlers)
	{
		Parent->PopAllDeferUntilAbortHandlers(Key);
	}
	DeferredPopAllOnAbortHandlers.Reset();

	Parent->CommitTasks.AddAll(std::move(CommitTasks));
	Parent->PreAbortTasks.AddAll(std::move(PreAbortTasks));
	Parent->AbortTasks.AddAll(std::move(AbortTasks));

	Parent->NewMemoryTracker.Merge(NewMemoryTracker);
}

bool FTransaction::AttemptToCommitOuterNest()
{
    AUTORTFM_ASSERT(!Parent);

	AUTORTFM_VERBOSE("About to run commit tasks!");
	Context->DumpState();
	AUTORTFM_VERBOSE("Running commit tasks...");

	PreAbortTasks.Reset();
	AbortTasks.Reset();

	AUTORTFM_SANITIZER_ONLY(ClosedWrites.Reset());

	CommitTasks.RemoveEachForward([] (TTask<void()>& Task)
	{ 
		Task();
	});

	CompletionTasks->RemoveEachForward([] (TTask<void()>& Task)
	{ 
		Task();
	});

	return true;
}

void FTransaction::SetOpenActiveValidatorEnabled(EMemoryValidationLevel NewMemoryValidationLevel, const void* ReturnAddress)
{
	AUTORTFM_ASSERT(NewMemoryValidationLevel != EMemoryValidationLevel::Disabled);
	CurrentMemoryValidationLevel = NewMemoryValidationLevel;
	CurrentOpenReturnAddress = ReturnAddress;

	if (AutoRTFM::ForTheRuntime::GetMemoryValidationThrottlingEnabled())
	{
		FOpenHashThrottler& Throttler = Context->GetOpenHashThrottler();
		if (!Throttler.ShouldHashFor(ReturnAddress))
		{
			CurrentMemoryValidationLevel = EMemoryValidationLevel::Disabled;
		}
		Throttler.Update();
	}

	SetState<EState::OpenActive>();
}

void FTransaction::SetOpenActive(EMemoryValidationLevel NewMemoryValidationLevel, const void* ReturnAddress)
{
	if (AUTORTFM_UNLIKELY(NewMemoryValidationLevel != EMemoryValidationLevel::Disabled))
	{
		AUTORTFM_MUST_TAIL return SetOpenActiveValidatorEnabled(NewMemoryValidationLevel, ReturnAddress);
	}

	CurrentMemoryValidationLevel = NewMemoryValidationLevel;
	CurrentOpenReturnAddress = ReturnAddress;
	
	// TODO: Validate if open -> open with different validation levels.
	WriteLogSnapshot = {};
	CurrentOpenReturnAddress = nullptr;

	SetState<EState::OpenActive>();
}

void FTransaction::SetClosedActive()
{
	SetState<EState::ClosedActive>();
}

void FTransaction::SetOpenInactive()
{
	SetState<EState::OpenInactive>();
}

void FTransaction::SetClosedInactive()
{
	SetState<EState::ClosedInactive>();
}

void FTransaction::SetActive()
{
	switch (CurrentState)
	{
		case EState::OpenActive:
		case EState::ClosedActive:
			break;
		case EState::OpenInactive:
			SetState<EState::OpenActive>();
			break;
		case EState::ClosedInactive:
			SetState<EState::ClosedActive>();
			break;
		default:
			AUTORTFM_FATAL("Invalid state");
	}
}

void FTransaction::SetInactive()
{
	switch (CurrentState)
	{
		case EState::OpenInactive:
		case EState::ClosedInactive:
			break;
		case EState::OpenActive:
			SetState<EState::OpenInactive>();
			break;
		case EState::ClosedActive:
			SetState<EState::ClosedInactive>();
			break;
		default:
			AUTORTFM_FATAL("Invalid state");
	}
}

void FTransaction::SetDone()
{
	SetState<EState::Done>();
}

template<FTransaction::EState NewState>
void FTransaction::SetState()
{
	AUTORTFM_ASSERT(NewState != CurrentState);
	
	Context->StateTransitionChanged();

	switch (CurrentState)
	{
		case EState::Uninitialized:
			AUTORTFM_ASSERT(NewState == EState::OpenActive || NewState == EState::ClosedActive);
			break;

		// OpenActive -> OpenInactive, ClosedActive or Done
		case EState::OpenActive:
			AUTORTFM_ASSERT(NewState == EState::OpenInactive || NewState == EState::ClosedActive || NewState == EState::Done);
			if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled)
			{
				ValidateWriteHash();
				WriteLogSnapshot = {};
			}
			else
			{
				AUTORTFM_ASSERT(WriteLogSnapshot.IsZero());
			}
			break;

		// ClosedActive -> ClosedInactive, OpenActive or Done
		case EState::ClosedActive:
			AUTORTFM_ASSERT(NewState == EState::ClosedInactive || NewState == EState::OpenActive || NewState == EState::Done);
			break;

		// ClosedActive -> OpenActive
		case EState::OpenInactive:
			AUTORTFM_ASSERT(NewState == EState::OpenActive);
			break;

		// ClosedInactive -> ClosedActive
		case EState::ClosedInactive:
			AUTORTFM_ASSERT(NewState == EState::ClosedActive);
			break;

		case EState::Done:
			AUTORTFM_FATAL("Once Done, the transaction cannot change state without a call to Reset()");
			break;

		default:
			AUTORTFM_FATAL("Invalid state");
			break;
	}

	// OpenInactive, ClosedActive or Done -> OpenActive
	if (NewState == EState::OpenActive) {
		if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled)
		{
			AUTORTFM_ASSERT(WriteLogSnapshot.IsZero());
			RecordWriteHash();
		}
	}

	CurrentState = NewState;
}

void FTransaction::DebugBreakIfMemoryValidationFails()
{
	if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled)
	{
		FWriteHash OldHash = WriteLogSnapshot.Hash;
		FWriteHash NewHash = CalculateNestedWriteHash(CurrentOpenReturnAddress);
		if (OldHash != NewHash)
		{
			AUTORTFM_WARN("DebugBreakIfInvalidMemoryHash() detected a change in hash");
			__builtin_debugtrap();
		}
	}
}

void FTransaction::RecordWriteHash()
{
	WriteLogSnapshot.StateTransitionCounter = Context->GetStateTransitionCounter();
	WriteLogSnapshot.NumWriteLogsHashed = WriteLog.Num();
	WriteLogSnapshot.Hash = CalculateNestedWriteHash(CurrentOpenReturnAddress);
}

#if PLATFORM_WINDOWS
// Used to identify the specific open write that causes a memory validation hash mismatch.
struct AUTORTFM_DISABLE_NO_SANITIZE FTransaction::FBadWriteIdentifier
{
	// Constructor
	// OpenCounter is the transaction state transition counter at the transition
	// to the open that caused the write log hash to change. 
	FBadWriteIdentifier(FStateTransitionCounter OpenCounter)
		: OpenCounter(OpenCounter)
	{
		// Disable the automatic open <-> closed memory validation while
		// attempting to find the specific write.
		AutoRTFM::ForTheRuntime::SetMemoryValidationLevel(EMemoryValidationLevel::Disabled);
	}

	// Destructor
	// Performs the following clean up:
	// * Uninstalls the vectored exception handler and restores the page write
	//   protection bits (if required).
	// * Removes the state transition callback from the FContext.
	// * Restores the original memory validation level.
	~FBadWriteIdentifier()
	{
		if (ExceptionHandler)
		{
			UninstallExceptionHandler();
			WriteUnprotectPages();
		}
		Context.OnStateTransitionChanged(TTask<void()>{});
		AutoRTFM::ForTheRuntime::SetMemoryValidationLevel(OldMemoryValidationLevel);
	}

	// The handler for all transaction state changes.
	// This is called by the callback passed to Context.OnStateTransitionChanged().
	// When the state transition counter value is equal to the counter value
	// observed for the open that caused the write log hash to change, we
	// perform a write-log hash snapshot, then write-protect all the pages for
	// the memory addresses in the write log, and install a vectored exception
	// handler to perform a hash check after each write to those pages.
	// When the state transition counter exceeds the counter value observed for
	// the open that caused the write log hash to change, we delete this
	// instance which will clean up all the things we changed.
	void OnTransactionStateChange()
	{
		if (Context.IsAborting())
		{
			// Likely called while cascade-aborting after the memory validator
			// fired. Wait until we've restarted the outer transaction.
			return;
		}

		const FStateTransitionCounter Counter = Context.GetStateTransitionCounter();
		if (Counter == OpenCounter)
		{
			// Counter has reached the value observed at the start of the bad
			// open. Write-protect the memory and install the VEH.
			AUTORTFM_WARN("Searching for bad write in open function...");
			FTransaction* Transaction = Context.GetCurrentTransaction();
			NumWriteLogsHashed = Transaction->WriteLog.Num();
			Hash = Transaction->CalculateNestedWriteHashWithLimit(NumWriteLogsHashed, nullptr);
			WriteProtectPages();
			InstallExceptionHandler();
		}
		else if (Counter > OpenCounter)
		{
			// Counter has exceeded the value observed at the start of the bad
			// open. Time to self-destruct.
			AUTORTFM_WARN("Failed to find bad write in open function");
			delete this;
		}
	}

	// Called by the VEH at the first occurrence of a hash mismatch.
	// Dumps the callstack, and then self-destructs.
	void OnBadWrite()
	{
		OnValidatorWriteHashMismatch(OldMemoryValidationLevel, "Open write to transactional memory found");
		delete this;
	}

	// Changes all the virtual memory pages in the addresses of the write log to
	// PAGE_READONLY.
	void WriteProtectPages()
	{
		ChangeWriteLogPageProtections(PAGE_READONLY);
	}

	// Changes all the virtual memory pages in the addresses of the write log to
	// PAGE_READWRITE.
	void WriteUnprotectPages()
	{
		ChangeWriteLogPageProtections(PAGE_READWRITE);
	}

	// Changes all the virtual memory pages in the addresses of the write log to
	// NewProtect.
	void ChangeWriteLogPageProtections(DWORD NewProtect)
	{
		for (FTransaction* T = Context.GetCurrentTransaction(); T; T = T->Parent)
		{
			for (FWriteLogEntry It : T->WriteLog)
			{
				ChangePageProtection(It.LogicalAddress, It.Size, /* OldProtect */ 0, NewProtect);
			}
		}
	}

	// Changes the page protection for the virtual memory pages that span
	// [Address, Address + Size) to NewProtect, if Address is not on the stack.
	// If OldProtect is not zero, asserts that the previous page protections for
	// those pages were equal to OldProtect.
	static void ChangePageProtection(void* Address, size_t Size, DWORD OldProtect, DWORD NewProtect)
	{
		if (!FContext::GetThreadStackRange().Contains(Address))
		{
			DWORD Prev = 0;
			BOOL Success = VirtualProtect(Address, Size, NewProtect, &Prev);
			AUTORTFM_ASSERT(Success);
			AUTORTFM_ASSERT(OldProtect == 0 || Prev == OldProtect);
		}
	}

	// Registers a vectored exception handler that will catch access violation
	// exceptions and single step exceptions.
	// Upon catching an access violation, enables the write protection bit for
	// the virtual memory page that triggered the access violation, and then
	// requests a single step to execute the write instruction that triggered
	// the exception. Once that write instruction is complete, a single-step
	// exception is raised and is caught again by the handler.
	// Upon catching the single-step exception, re-disables the write protection
	// bit for the virtual memory page that triggered the access violation and
	// performs a write log hash, which is compared against the hash snapshotted
	// when the VEH was originally installed. If the hashes differ, then we've
	// found the offending write, and we call OnBadWrite().
	void InstallExceptionHandler()
	{
		AUTORTFM_ASSERT(!ExceptionHandler);
		static FBadWriteIdentifier* Self;
		Self = this;
		ExceptionHandler = AddVectoredExceptionHandler(/* CALL_FIRST */ 1, [](_EXCEPTION_POINTERS* Info) -> LONG
		{
			static void* PageAddress = nullptr;
			if (Info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
			{
				AUTORTFM_ASSERT(PageAddress == nullptr);
				PageAddress = reinterpret_cast<void*>(Info->ExceptionRecord->ExceptionInformation[1]);
				
				// Temporarily unprotect the page so we can step past the write
				ChangePageProtection(PageAddress, 1, PAGE_READONLY, PAGE_READWRITE);

				// Request a single step
				Info->ContextRecord->EFlags |= 0x100;

				return EXCEPTION_CONTINUE_EXECUTION;
			}
			if (Info->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP)
			{
				AUTORTFM_ASSERT(PageAddress != nullptr);

				// Re-protect the page
				ChangePageProtection(PageAddress, 1, PAGE_READWRITE, PAGE_READONLY);
				PageAddress = nullptr;
				
				if (FTransaction* Transaction = FContext::Get()->GetCurrentTransaction())
				{
					FWriteHash NewHash = Transaction->CalculateNestedWriteHashWithLimit(Self->NumWriteLogsHashed, nullptr);
					if (NewHash != Self->Hash)
					{
						Self->OnBadWrite();
					}
				}
				return EXCEPTION_CONTINUE_EXECUTION;
			}
			return EXCEPTION_CONTINUE_SEARCH;
		});
	}

	// Uninstalls the VEH installed by InstallExceptionHandler().
	void UninstallExceptionHandler()
	{
		AUTORTFM_ASSERT(ExceptionHandler);
		RemoveVectoredExceptionHandler(ExceptionHandler);
		ExceptionHandler = nullptr;
	}

	// The transaction transition counter value at the start of the open that
	// triggered the original memory validation failure.
	FStateTransitionCounter const OpenCounter;

	// The FContext instance. Stored for easy retrieval.
	FContext& Context = *FContext::Get();

	// The original memory validation level before being temporarily disabled.
	EMemoryValidationLevel const OldMemoryValidationLevel = AutoRTFM::ForTheRuntime::GetMemoryValidationLevel();

	// A handle to the installed vectored exception handler.
	PVOID ExceptionHandler = nullptr;

	// The write log hash snapshot taken before installing the VEH.
	FWriteHash Hash = 0;

	// The number of write logs hashed to produce Hash.
	size_t NumWriteLogsHashed = 0;
};
#endif

void FTransaction::ValidateWriteHash()
{
	const FWriteHash OldHash = WriteLogSnapshot.Hash;
	const FWriteHash NewHash = CalculateNestedWriteHash(CurrentOpenReturnAddress);

	if (OldHash != NewHash)
	{
		std::string Message =
			"Memory modified in a transaction was also modified in an call to AutoRTFM::Open().\n"
			"This may lead to memory corruption if the transaction is aborted.";

		if (AutoRTFM::ForTheRuntime::GetMemoryValidationWriteIdentifierEnabled())
		{
#if PLATFORM_WINDOWS
			if (Context->IsAborting())
			{
				// TODO: Support this.
				Message += "\nWrite identifier is enabled, but cannot currently identify offending write as the context is aborting.";
			}
			else
			{
				Message += "\nWrite identifier is enabled. Attempting to identify the offending write...";
				AUTORTFM_WARN("%s", Message.c_str());

				FBadWriteIdentifier* BadWriteFinder = new FBadWriteIdentifier(WriteLogSnapshot.StateTransitionCounter);
				
				Context->OnStateTransitionChanged([BadWriteFinder] { BadWriteFinder->OnTransactionStateChange(); });

				// Clear the validation level and write log snapshot to prevent this
				// getting called again when changing state for the retry. 
				CurrentMemoryValidationLevel = EMemoryValidationLevel::Disabled;
				WriteLogSnapshot = {};
				
				// Retry the transaction.
				Context->AbortTransaction(EContextStatus::AbortedByCascadingRetry);
				// Note: AbortTransaction() throws, so the below is unreachable.
			}
#else
			Message += "\nWrite identifier is enabled, but not supported on this platform.";
#endif
		}

		OnValidatorWriteHashMismatch(CurrentMemoryValidationLevel, Message.c_str());
	}
}

void FTransaction::OnValidatorWriteHashMismatch(EMemoryValidationLevel MemoryValidationLevel, const char* Message, ...)
{
	va_list Args;
	va_start(Args, Message);
	switch (MemoryValidationLevel)
	{
		case EMemoryValidationLevel::Default:
		case EMemoryValidationLevel::Disabled:
			break;
		case EMemoryValidationLevel::Warn:
			LogWithCallstackV(autortfm_log_warn, Message, Args);
			break;
		case EMemoryValidationLevel::Error:
			if (!ForTheRuntime::GetEnsureOnInternalAbort())
			{
				AUTORTFM_FATAL_V(Message, Args);
			}
			else
			{
				AUTORTFM_ENSURE_MSG_V(false, Message, Args);
			}
			break;
	}
	va_end(Args);
}

FTransaction::FWriteHash FTransaction::CalculateNestedWriteHash(const void *FunctionAddress) const
{
	const FWriteHash Hash = CalculateNestedWriteHashWithLimit(WriteLogSnapshot.NumWriteLogsHashed, FunctionAddress);
	Context->GetOpenHashThrottler().Update();
	return Hash;
}

FTransaction::FWriteHash FTransaction::CalculateNestedWriteHashWithLimit(size_t NumWriteEntries, const void *FunctionAddress) const
{
	FWriteHash Hash = 0;
	if (nullptr != Parent)
	{
		Hash = 31 * Parent->CalculateNestedWriteHashWithLimit(Parent->WriteLog.Num(), FunctionAddress);
	}
	{
		FOpenHashThrottler::FHashScope Profile(Context->GetOpenHashThrottler(), FunctionAddress, WriteLog);
		Hash ^= WriteLog.Hash(NumWriteEntries);
	}
	return Hash;
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
