// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileSessionImpl.h"

#include "CompileContextImpl.h"

#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseCompileSession, Display, All);

static TAutoConsoleVariable<bool> CVarPedanticContentHash(
	TEXT("VerseIncremental.PedanticContentHash"),
	true,
	TEXT("When a typed data item is finalized, load its saved blob into a scratch value, save that again, and report an error if the hash differs from the content hash."));

FCompileSession::FCompileSession(ICompileFileSystem& InFileSystem)
	: FileSystem(InFileSystem)
{
	check(GCurrentCompileSession == nullptr);
	GCurrentCompileSession = this;
}

FCompileSession::~FCompileSession()
{
	check(GCurrentCompileSession == this);
	GCurrentCompileSession = nullptr;

	for (const TPair<FIoHash, FHandleEntry>& Handle : Handles)
	{
		if (Handle.Value.Object != nullptr)
		{
			Handle.Value.Type->Destroy(Handle.Value.Object);
			FMemory::Free(Handle.Value.Object);
		}
	}
}

void FCompileSession::Execute()
{
	StartReadyPendingQueries();

	while (!ReadyToExecute.IsEmpty())
	{
		TUniquePtr<FExecutingQuery> Executing = MoveTemp(ReadyToExecute[0]);
		ReadyToExecute.RemoveAt(0);

		Executing->Context.WaitingOnIdentity = FIoHash();
		Executing->Context.FilledIdentities.Reset();

		{
			TGuardValue<ICompileContext*> CurrentContextGuard(GCurrentCompileContext, &Executing->Context);
			Executing->Fiber.Resume();
		}

		if (Executing->Fiber.IsFinished())
		{
			const FIoHash OutputIdentity = MakeHandleIdentity(Executing->Record.Request.Identity, 0);
			const bool bFinalizedOutput = GetDataItemState(OutputIdentity) == EDataItemState::Finalized;
			if (!bFinalizedOutput)
			{
				const FQueryRegistration* Registration = FindQueryRegistrationByBaseIdentity(Executing->Record.Request.BaseIdentity);
				UE_LOGF(LogVerseCompileSession, Error, "Query %hs returned without finalizing its output handle %ls.",
					Registration != nullptr ? Registration->Name : "<unregistered>", *LexToString(OutputIdentity));
			}
			check(bFinalizedOutput);

			Executing->Record.State = EQueryExecutionState::Completed;
			Executing->Record.Result.NumHandles = 1;

			for (uint32 Index = 0; Index < Executing->Record.Result.NumHandles; ++Index)
			{
				const FIoHash OwnIdentity = MakeHandleIdentity(Executing->Record.Request.Identity, Index);
				Executing->Context.OpenedHandles.RemoveAll([&OwnIdentity](const FOpenedHandle& Opened) { return Opened.Identity == OwnIdentity; });
			}
			Executing->Record.Result.OpenedHandles = MoveTemp(Executing->Context.OpenedHandles);
		}

		WakeWaitingQueries(Executing->Context.FilledIdentities);
		StartReadyPendingQueries();

		if (!Executing->Fiber.IsFinished())
		{
			checkf(!Executing->Context.WaitingOnIdentity.IsZero(), TEXT("A query suspended without a handle to wait on."));
			checkf(GetDataItemState(Executing->Context.WaitingOnIdentity) != EDataItemState::Finalized, TEXT("A query suspended on a handle that is already finalized."));
			WaitingForDependency.Add(MoveTemp(Executing));
		}
	}

	checkf(PendingQueries.IsEmpty() && WaitingForDependency.IsEmpty(), TEXT("%d pending and %d suspended queries, and none can run: each waits for a handle that nothing fills in."), PendingQueries.Num(), WaitingForDependency.Num());
}

void FCompileSession::StartReadyPendingQueries()
{
	for (int32 Index = 0; Index < PendingQueries.Num();)
	{
		FExecutionRecord& Record = *PendingQueries[Index];
		if (AreInputsFilled(Record.Request))
		{
			Record.State = EQueryExecutionState::Executing;
			ReadyToExecute.Add(MakeUnique<FExecutingQuery>(Record, *this));
			++QueryCounters.NumRun;
			PendingQueries.RemoveAt(Index);
		}
		else
		{
			++Index;
		}
	}
}

void FCompileSession::WakeWaitingQueries(const TArray<FIoHash>& FilledIdentities)
{
	for (int32 Index = 0; Index < WaitingForDependency.Num();)
	{
		if (FilledIdentities.Contains(WaitingForDependency[Index]->Context.WaitingOnIdentity))
		{
			ReadyToExecute.Add(MoveTemp(WaitingForDependency[Index]));
			WaitingForDependency.RemoveAt(Index);
		}
		else
		{
			++Index;
		}
	}
}

bool FCompileSession::AreInputsFilled(const FQueryRequest& Request)
{
	for (const FIoHash& InputIdentity : Request.InputHandleDependencies)
	{
		if (GetDataItemState(InputIdentity) != EDataItemState::Finalized)
		{
			return false;
		}
	}
	return true;
}

EQueryExecutionState FCompileSession::GetQueryExecutionState(const FIoHash& QueryIdentity)
{
	const TUniquePtr<FExecutionRecord>* Record = ExecutionRecords.Find(QueryIdentity);
	return Record != nullptr ? (*Record)->State : EQueryExecutionState::NotRequested;
}

void FCompileSession::CreateHandle(const FIoHash& Identity, const FIoHash& ProducingQuery)
{
	check(!Identity.IsZero() && !Handles.Contains(Identity));

	FHandleEntry Handle;
	Handle.ProducingQuery = ProducingQuery;
	Handles.Add(Identity, MoveTemp(Handle));
}

void FCompileSession::CountReusedRequest(const FIoHash& QueryIdentity)
{
	if (GetQueryExecutionState(QueryIdentity) == EQueryExecutionState::Completed)
	{
		++QueryCounters.NumReusedFinished;
	}
	else
	{
		++QueryCounters.NumReusedInProgress;
	}
}

void FCompileSession::FinalizeDataItem(const FIoHash& Identity, void* Object, const FDataItemType* Type)
{
	check(Object != nullptr && Type != nullptr);

	FHandleEntry& Handle = GetHandleEntry(Identity);
	checkf(Handle.State == EDataItemState::Pending, TEXT("Handle %ls was finalized twice."), *LexToString(Identity));

	Handle.Type = Type;
	Handle.Object = Object;
	FinalizeWithContent(Handle, Type->Save(Object));

	if (CVarPedanticContentHash.GetValueOnAnyThread())
	{
		TArray64<uint8> BlobAgain;
		if (!Type->Resave(MakeMemoryView(Contents.FindChecked(Handle.ContentHash)), BlobAgain))
		{
			UE_LOGF(LogVerseCompileSession, Error, "Handle %ls: the saved value could not be loaded back.", *LexToString(Identity));
		}
		else
		{
			const FIoHash HashAgain = FIoHash::HashBuffer(BlobAgain.GetData(), static_cast<uint64>(BlobAgain.Num()));
			if (HashAgain != Handle.ContentHash)
			{
				UE_LOGF(LogVerseCompileSession, Error, "Handle %ls: the value does not survive a save and load. Content hash %ls, after loading and saving again %ls.",
					*LexToString(Identity), *LexToString(Handle.ContentHash), *LexToString(HashAgain));
			}
		}
	}
}

void FCompileSession::FinalizeDataItemBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes)
{
	FHandleEntry& Handle = GetHandleEntry(Identity);
	checkf(Handle.State == EDataItemState::Pending, TEXT("Handle %ls was finalized twice."), *LexToString(Identity));

	FinalizeWithContent(Handle, MoveTemp(Bytes));
}

void FCompileSession::FinalizeWithContent(FHandleEntry& Handle, TArray64<uint8>&& Bytes)
{
	Handle.ContentHash = FIoHash::HashBuffer(Bytes.GetData(), static_cast<uint64>(Bytes.Num()));
	Handle.State = EDataItemState::Finalized;

	if (!Contents.Contains(Handle.ContentHash))
	{
		Contents.Add(Handle.ContentHash, MoveTemp(Bytes));
	}
}

void FCompileSession::FinalizeEmptyDataItem(const FIoHash& Identity)
{
	FHandleEntry& Handle = GetHandleEntry(Identity);
	checkf(Handle.State == EDataItemState::Pending, TEXT("Handle %ls was finalized twice."), *LexToString(Identity));

	Handle.State = EDataItemState::Finalized;
}

EDataItemState FCompileSession::GetDataItemState(const FIoHash& Identity)
{
	return GetHandleEntry(Identity).State;
}

FIoHash FCompileSession::GetDataItemProducingQuery(const FIoHash& Identity)
{
	return GetHandleEntry(Identity).ProducingQuery;
}

void* FCompileSession::GetDataItem(const FIoHash& Identity)
{
	const FHandleEntry& Handle = GetFinalizedHandleEntry(Identity);
	if (Handle.ContentHash.IsZero())
	{
		return nullptr;
	}
	return Handle.Type != nullptr ? Handle.Object : Contents.FindChecked(Handle.ContentHash).GetData();
}

bool FCompileSession::IsDataItemEmpty(const FIoHash& Identity)
{
	return GetFinalizedHandleEntry(Identity).ContentHash.IsZero();
}

FMemoryView FCompileSession::GetDataItemBytes(const FIoHash& Identity)
{
	const FHandleEntry& Handle = GetFinalizedHandleEntry(Identity);
	checkf(Handle.Type == nullptr, TEXT("Handle %ls holds a typed value, not raw bytes."), *LexToString(Identity));
	return Handle.ContentHash.IsZero() ? FMemoryView() : MakeMemoryView(Contents.FindChecked(Handle.ContentHash));
}

FIoHash FCompileSession::GetDataItemContentHash(const FIoHash& Identity)
{
	return GetFinalizedHandleEntry(Identity).ContentHash;
}

FCompileSession::FHandleEntry& FCompileSession::GetHandleEntry(const FIoHash& Identity)
{
	FHandleEntry* Handle = Handles.Find(Identity);
	checkf(Handle != nullptr, TEXT("Handle %ls does not exist."), *LexToString(Identity));
	return *Handle;
}

FCompileSession::FHandleEntry& FCompileSession::GetFinalizedHandleEntry(const FIoHash& Identity)
{
	FHandleEntry& Handle = GetHandleEntry(Identity);
	checkf(Handle.State == EDataItemState::Finalized, TEXT("Handle %ls was read before it was finalized."), *LexToString(Identity));
	return Handle;
}

void FCompileSession::EnqueueQuery(FQueryRequest&& Query)
{
	check(!ExecutionRecords.Contains(Query.Identity));

	CreateHandle(MakeHandleIdentity(Query.Identity, 0), Query.Identity);

	const FIoHash Identity = Query.Identity;
	TUniquePtr<FExecutionRecord>& Record = ExecutionRecords.Add(Identity, MakeUnique<FExecutionRecord>());
	Record->Request = MoveTemp(Query);
	PendingQueries.Add(Record.Get());
}
