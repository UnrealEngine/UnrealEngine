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

	for (const FDataItem& DataItem : DataItems)
	{
		if (DataItem.Type != nullptr)
		{
			DataItem.Type->Destroy(DataItem.Memory);
		}
		FMemory::Free(DataItem.Memory);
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
			Executing->Context.FinalizeAllocatedHandles();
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
	for (const FIoHash& InputIdentity : Request.InputIdentities)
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

void FCompileSession::CreateDataItemSlot(const FIoHash& Identity)
{
	check(!Identity.IsZero() && !DataItemIndices.Contains(Identity));

	DataItemIndices.Add(Identity, DataItems.AddDefaulted());
	DataItems.Last().Identity = Identity;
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

void* FCompileSession::AllocateDataItem(const FIoHash& Identity, uint64 Size, uint64 Alignment, const FDataItemType* Type)
{
	FDataItem& DataItem = GetDataItemSlot(Identity);
	checkf(DataItem.State == EDataItemState::Pending, TEXT("Handle %ls was allocated twice, or after it was finalized as empty."), *LexToString(Identity));

	DataItem.Memory = FMemory::MallocZeroed(Size, static_cast<uint32>(Alignment));
	DataItem.Size = Size;
	DataItem.Type = Type;
	DataItem.State = EDataItemState::Allocated;
	return DataItem.Memory;
}

void FCompileSession::FinalizeDataItem(const FIoHash& Identity)
{
	FDataItem& DataItem = GetDataItemSlot(Identity);
	check(DataItem.State == EDataItemState::Allocated);

	if (DataItem.Type == nullptr)
	{
		DataItem.ContentHash = FIoHash::HashBuffer(DataItem.Memory, DataItem.Size);
	}
	else
	{
		DataItem.SavedBlob = DataItem.Type->Save(DataItem.Memory);
		const TArray64<uint8>& Blob = DataItem.SavedBlob;
		DataItem.ContentHash = FIoHash::HashBuffer(Blob.GetData(), static_cast<uint64>(Blob.Num()));

		if (CVarPedanticContentHash.GetValueOnAnyThread())
		{
			TArray64<uint8> BlobAgain;
			if (!DataItem.Type->Resave(MakeMemoryView(Blob), BlobAgain))
			{
				UE_LOGF(LogVerseCompileSession, Error, "Handle %ls: the saved value could not be loaded back.", *LexToString(Identity));
			}
			else
			{
				const FIoHash HashAgain = FIoHash::HashBuffer(BlobAgain.GetData(), static_cast<uint64>(BlobAgain.Num()));
				if (HashAgain != DataItem.ContentHash)
				{
					UE_LOGF(LogVerseCompileSession, Error, "Handle %ls: the value does not survive a save and load. Content hash %ls, after loading and saving again %ls.",
						*LexToString(Identity), *LexToString(DataItem.ContentHash), *LexToString(HashAgain));
				}
			}
		}
	}

	DataItem.State = EDataItemState::Finalized;
}

void FCompileSession::FinalizeEmptyDataItem(const FIoHash& Identity)
{
	FDataItem& DataItem = GetDataItemSlot(Identity);
	checkf(DataItem.State == EDataItemState::Pending, TEXT("Handle %ls was finalized as empty after it was allocated or finalized."), *LexToString(Identity));

	DataItem.State = EDataItemState::Finalized;
	DataItem.bEmpty = true;
}

EDataItemState FCompileSession::GetDataItemState(const FIoHash& Identity)
{
	return GetDataItemSlot(Identity).State;
}

void* FCompileSession::GetDataItem(const FIoHash& Identity)
{
	const FDataItem& DataItem = GetDataItemSlot(Identity);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %ls was read before it was finalized."), *LexToString(Identity));
	return DataItem.Memory;
}

bool FCompileSession::IsDataItemEmpty(const FIoHash& Identity)
{
	const FDataItem& DataItem = GetDataItemSlot(Identity);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %ls was read before it was finalized."), *LexToString(Identity));
	return DataItem.bEmpty;
}

FMemoryView FCompileSession::GetDataItemBytes(const FIoHash& Identity)
{
	const FDataItem& DataItem = GetDataItemSlot(Identity);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %ls was read before it was finalized."), *LexToString(Identity));
	return FMemoryView(DataItem.Memory, DataItem.Size);
}

FIoHash FCompileSession::GetDataItemContentHash(const FIoHash& Identity)
{
	const FDataItem& DataItem = GetDataItemSlot(Identity);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %ls was read before it was finalized."), *LexToString(Identity));
	return DataItem.ContentHash;
}

FCompileSession::FDataItem& FCompileSession::GetDataItemSlot(const FIoHash& Identity)
{
	const int32* Index = DataItemIndices.Find(Identity);
	checkf(Index != nullptr, TEXT("Handle %ls does not exist."), *LexToString(Identity));
	return DataItems[*Index];
}

void FCompileSession::EnqueueQuery(FQueryRequest&& Query)
{
	check(!ExecutionRecords.Contains(Query.Identity));

	CreateDataItemSlot(MakeHandleIdentity(Query.Identity, 0));

	const FIoHash Identity = Query.Identity;
	TUniquePtr<FExecutionRecord>& Record = ExecutionRecords.Add(Identity, MakeUnique<FExecutionRecord>());
	Record->Request = MoveTemp(Query);
	PendingQueries.Add(Record.Get());
}
