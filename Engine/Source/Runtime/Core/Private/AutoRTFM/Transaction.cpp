// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "Transaction.h"
#include "ContextStatus.h"
#include "CallNestInlines.h"
#include "GlobalData.h"
#include "HAL/Platform.h"
#include "Hash/xxhash.h"
#include "Logging/LogMacros.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AssertionMacros.h"
#include "TransactionInlines.h"
#include "HitSet.h"
#include "Utils.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace AutoRTFM
{
	
void FTransaction::Resurrect(FContext* const InContext)
{
	ASSERT(Context == InContext)
	Parent = nullptr;
	StatDepth = 1;
	RecordedWriteHash = 0;
	NumWriteLogsHashed = 0;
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

FTransaction::FTransaction(FContext* Context)
    : Context(Context)
	, CommitTasks(Context->GetTaskPool())
	, AbortTasks(Context->GetTaskPool())
{
	Resurrect(Context);
}

FTransaction::~FTransaction()
{
	Suppress();
}

void FTransaction::Initialize(FTransaction* Parent_, bool bIsStackScoped_, FStackRange StackRange_)
{
	ASSERT(CurrentState == EState::Uninitialized);

	Parent = Parent_;
	bIsStackScoped = bIsStackScoped_;
	StackRange = StackRange_;

	// For stats, record the nested depth of the transaction.
	if (Parent)
	{
		StatDepth = Parent->StatDepth + 1;
	}

	Stats.Collect<EStatsKind::AverageTransactionDepth>(StatDepth);
	Stats.Collect<EStatsKind::MaximumTransactionDepth>(StatDepth);
}

void FTransaction::Reset()
{
	ASSERT(IsDone());

	CommitTasks.Reset();
	AbortTasks.Reset();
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

	ASSERT(IsFresh());
}

bool FTransaction::IsFresh() const
{
    return HitSet.IsEmpty()
        && NewMemoryTracker.IsEmpty()
        && WriteLog.IsEmpty()
        && CommitTasks.IsEmpty()
        && AbortTasks.IsEmpty()
        && !IsDone()
		&& DeferredPopOnCommitHandlers.IsEmpty()
		&& DeferredPopOnAbortHandlers.IsEmpty()
		&& DeferredPopAllOnCommitHandlers.IsEmpty()
		&& DeferredPopAllOnAbortHandlers.IsEmpty();
}

void FTransaction::AbortWithoutThrowing()
{
	UE_LOG(LogAutoRTFM, Verbose, TEXT("Aborting '%hs'!"), GetContextStatusName(Context->GetStatus()));

    ASSERT(Context->IsAborting());

    Stats.Collect<EStatsKind::Abort>();
    CollectStats();

	// Ensure that we enter the done state before applying the commit, as this
	// will ensure the open-memory validation is performed before the write log
	// is cleared.
	SetDone();

    // Call the destructors of all the OnCommit functors before undoing the transactional memory and
    // calling the OnAbort callbacks. This is important as the callback functions may have captured
    // variables that are depending on the allocated memory.
    CommitTasks.Reset();

    Undo();
	AbortTasks.RemoveEachBackward([&](TTask<void()>& Task)
    { 
        Task();
    });

    if (IsNested())
    {
		ASSERT(Parent);
    }
    else
    {
		ASSERT(Context->IsAborting());
    }
}

void FTransaction::AbortAndThrow()
{
    AbortWithoutThrowing();
	Context->Throw();
}

bool FTransaction::AttemptToCommit()
{
    ASSERT(Context->GetStatus() == EContextStatus::Committing);
    ASSERT(Context->GetCurrentTransaction() == this);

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
	UE_LOG(LogAutoRTFM, Verbose, TEXT("Undoing a transaction..."));
	ASSERT(IsDone());

	int VerboseCounter = 0;
	int Num = WriteLog.Num();
	for(auto Iter = WriteLog.rbegin(); Iter != WriteLog.rend(); ++Iter)
    {
		FWriteLogEntry Entry = *Iter;
        // No write records should be within the transaction's stack range.
        ensure(!IsOnStack(Entry.LogicalAddress));

		if (UE_LOG_ACTIVE(LogAutoRTFM, Verbose))
		{
			TStringBuilder<1024> Builder;

			Builder.Appendf(TEXT("%4d [UNDO] %p %4llu : [ "), Num - VerboseCounter - 1, Entry.LogicalAddress, Entry.Size);

			std::byte* Current = Entry.LogicalAddress;
			std::byte* Old = Entry.Data;

			for (size_t i = 0; i < Entry.Size; i++)
			{
				Builder.Appendf(TEXT("%02X "), Current[i]);
			}

			Builder << TEXT("] -> [ ");

			for (size_t i = 0; i < Entry.Size; i++)
			{
				Builder.Appendf(TEXT("%02X "), Old[i]);
			}

			Builder << TEXT("]");

			UE_LOG(LogAutoRTFM, Verbose, TEXT("%s"), Builder.ToString());
		}

        memcpy(Entry.LogicalAddress, Entry.Data, Entry.Size);

		VerboseCounter++;
    }

	UE_LOG(LogAutoRTFM, Verbose, TEXT("Undone a transaction!"));
}

void FTransaction::CommitNested()
{
    ASSERT(Parent);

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
			HitSetEntry.bNoMemoryValidation = Write.bNoMemoryValidation;

			if (Parent->HitSet.FindOrTryInsert(HitSetEntry))
			{
				continue; // Don't duplicate the write-log entry.
			}
		}

		Parent->WriteLog.Push(Write);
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

    Parent->CommitTasks.AddAll(MoveTemp(CommitTasks));
    Parent->AbortTasks.AddAll(MoveTemp(AbortTasks));

    Parent->NewMemoryTracker.Merge(NewMemoryTracker);
}

bool FTransaction::AttemptToCommitOuterNest()
{
    ASSERT(!Parent);

	UE_LOG(LogAutoRTFM, Verbose, TEXT("About to run commit tasks!"));
	Context->DumpState();
	UE_LOG(LogAutoRTFM, Verbose, TEXT("Running commit tasks..."));

    AbortTasks.Reset();

    CommitTasks.RemoveEachForward([] (TTask<void()>& Task)
    { 
        Task();
    });

    return true;
}

void FTransaction::SetOpenActive(EMemoryValidationLevel NewMemoryValidationLevel, const void* ReturnAddress)
{
	CurrentMemoryValidationLevel = NewMemoryValidationLevel;
	CurrentOpenReturnAddress = ReturnAddress;

	if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled &&
		AutoRTFM::ForTheRuntime::GetMemoryValidationThrottlingEnabled())
	{
		FOpenHashThrottler& Throttler = Context->GetOpenHashThrottler();
		if (!Throttler.ShouldHashFor(ReturnAddress))
		{
			CurrentMemoryValidationLevel = EMemoryValidationLevel::Disabled;
		}
		Throttler.Update();
	}

	if (CurrentMemoryValidationLevel == EMemoryValidationLevel::Disabled)
	{
		// TODO: Validate if open -> open with different validation levels.
		RecordedWriteHash = 0;
		NumWriteLogsHashed = 0;
		CurrentOpenReturnAddress = nullptr;
	}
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
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Invalid state"));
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
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Invalid state"));
	}
}

void FTransaction::SetDone()
{
	SetState<EState::Done>();
}

template<FTransaction::EState NewState>
void FTransaction::SetState()
{
	ASSERT(NewState != CurrentState);

	switch (CurrentState)
	{
		case EState::Uninitialized:
			ASSERT(NewState == EState::OpenActive || NewState == EState::ClosedActive);
			break;

		// OpenActive -> OpenInactive, ClosedActive or Done
		case EState::OpenActive:
			ASSERT(NewState == EState::OpenInactive || NewState == EState::ClosedActive || NewState == EState::Done);
			if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled)
			{
				ValidateWriteHash();
				RecordedWriteHash = 0;
				NumWriteLogsHashed = 0;
			}
			else
			{
				ASSERT(RecordedWriteHash == 0 && NumWriteLogsHashed == 0);
			}
			break;

		// ClosedActive -> ClosedInactive, OpenActive or Done
		case EState::ClosedActive:
			ASSERT(NewState == EState::ClosedInactive || NewState == EState::OpenActive || NewState == EState::Done);
			break;

		// ClosedActive -> OpenActive
		case EState::OpenInactive:
			ASSERT(NewState == EState::OpenActive);
			break;

		// ClosedInactive -> ClosedActive
		case EState::ClosedInactive:
			ASSERT(NewState == EState::ClosedActive);
			break;

		case EState::Done:
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Once Done, the transaction cannot change state without a call to Reset()"));
			break;

		default:
			UE_LOG(LogAutoRTFM, Fatal, TEXT("Invalid state"));
			break;
	}

	// OpenInactive, ClosedActive or Done -> OpenActive
	if (NewState == EState::OpenActive) {
		if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled)
		{
			ASSERT(RecordedWriteHash == 0 && NumWriteLogsHashed == 0);
			RecordWriteHash();
		}
	}

	CurrentState = NewState;
}

void FTransaction::DebugBreakIfMemoryValidationFails()
{
	if (CurrentMemoryValidationLevel != EMemoryValidationLevel::Disabled)
	{
		FWriteHash OldHash = RecordedWriteHash;
		FWriteHash NewHash = CalculateNestedWriteHash();
		if (OldHash != NewHash)
		{
			UE_LOG(LogAutoRTFM, Warning, TEXT("DebugBreakIfInvalidMemoryHash() detected a change in hash"));
			PLATFORM_BREAK();
		}
	}
}

void FTransaction::RecordWriteHash()
{
	NumWriteLogsHashed = WriteLog.Num();
	RecordedWriteHash = CalculateNestedWriteHash();
	Context->GetOpenHashThrottler().Update();
}

void FTransaction::ValidateWriteHash() const
{
	FWriteHash OldHash = RecordedWriteHash;
	FWriteHash NewHash = CalculateNestedWriteHash();
	Context->GetOpenHashThrottler().Update();

	static constexpr TCHAR Message[] =
		TEXT("Memory modified in a transaction was also modified in an call to AutoRTFM::Open(). ")
		TEXT("This may lead to memory corruption if the transaction is aborted.");
	if (UNLIKELY(OldHash != NewHash))
	{
		if (CurrentMemoryValidationLevel == EMemoryValidationLevel::Warn)
		{
			UE_LOG(LogAutoRTFM, Warning, Message);
		}
		else
		{
			if (!ForTheRuntime::GetEnsureOnInternalAbort())
			{
				UE_LOG(LogAutoRTFM, Fatal, Message);
			}
			else
			{
				ensureMsgf(OldHash == NewHash, Message);
			}
		}
	}
}

FTransaction::FWriteHash FTransaction::CalculateNestedWriteHash() const
{
	return CalculateNestedWriteHashWithLimit(NumWriteLogsHashed, CurrentOpenReturnAddress);
}

FTransaction::FWriteHash FTransaction::CalculateNestedWriteHashWithLimit(size_t NumWriteEntries, const void *OpenReturnAddress) const
{
	FXxHash64Builder Hasher;
	if (nullptr != Parent)
	{
		FWriteHash ParentHash = Parent->CalculateNestedWriteHashWithLimit(Parent->WriteLog.Num(), OpenReturnAddress);
		Hasher.Update(&ParentHash, sizeof(ParentHash));
	}

	FOpenHashThrottler::FHashScope Profile(Context->GetOpenHashThrottler(), OpenReturnAddress, WriteLog);

	size_t WriteIndex = 0;

	using FSmallValue = uint64;
	FSmallValue SmallValue = 0;
	for(auto Iter = WriteLog.begin(); Iter != WriteLog.end(); ++Iter, ++WriteIndex)
	{
		if (WriteIndex == NumWriteEntries)
		{
			break;
		}

		const FWriteLogEntry& Entry = *Iter;
		if (UNLIKELY(Entry.bNoMemoryValidation))
		{
			continue; // Next write
		}

		if (Entry.Size > sizeof(FSmallValue))
		{
			Hasher.Update(Entry.LogicalAddress, Entry.Size);
		}

		const uintptr_t Address = reinterpret_cast<uintptr_t>(Entry.LogicalAddress);
		switch (Entry.Size)
		{
			case 8:
				if (LIKELY((Address & 7) == 0))
				{
					uint64 Load = *reinterpret_cast<uint64 const*>(Entry.LogicalAddress);
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Load);
				}
				break;

			case 4:
				if (LIKELY((Address & 3) == 0))
				{
					uint32 Load = *reinterpret_cast<uint32 const*>(Entry.LogicalAddress);
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Load);
				}
				break;

			case 2:
				if (LIKELY((Address & 1) == 0))
				{
					uint16 Load = *reinterpret_cast<uint16 const*>(Entry.LogicalAddress);
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Load);
				}
				break;

			case 1:
				SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Entry.LogicalAddress[0]);
				break;

			default:
				// Unaligned / non-POT write.
				for (size_t I = 0; I < Entry.Size; I++)
				{
					SmallValue = (SmallValue * 31) ^ static_cast<FSmallValue>(Entry.LogicalAddress[I]);
				}
				break;
		}

	}
	Hasher.Update(&SmallValue, sizeof(SmallValue));

	auto Hash = Hasher.Finalize().Hash;
	static_assert(std::is_same_v<decltype(Hash), FWriteHash>, "FWriteHash type mismatch");
	return Hash;
}

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
