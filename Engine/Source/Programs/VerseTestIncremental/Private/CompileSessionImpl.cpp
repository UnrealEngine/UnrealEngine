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

		Executing->Context.WaitingOnHandleId = 0;
		Executing->Context.FilledHandleIds.Reset();

		{
			TGuardValue<ICompileContext*> CurrentContextGuard(GCurrentCompileContext, &Executing->Context);
			Executing->Fiber.Resume();
		}

		if (Executing->Fiber.IsFinished())
		{
			Executing->Context.FinalizeAllocatedHandles();
		}

		WakeWaitingQueries(Executing->Context.FilledHandleIds);
		StartReadyPendingQueries();

		if (!Executing->Fiber.IsFinished())
		{
			checkf(Executing->Context.WaitingOnHandleId != 0, TEXT("A query suspended without a handle to wait on."));
			checkf(GetDataItemState(Executing->Context.WaitingOnHandleId) != EDataItemState::Finalized, TEXT("A query suspended on a handle that is already finalized."));
			WaitingForDependency.Add(MoveTemp(Executing));
		}
	}

	checkf(PendingQueries.IsEmpty() && WaitingForDependency.IsEmpty(), TEXT("%d pending and %d suspended queries, and none can run: each waits for a handle that nothing fills in."), PendingQueries.Num(), WaitingForDependency.Num());
}

void FCompileSession::StartReadyPendingQueries()
{
	for (int32 Index = 0; Index < PendingQueries.Num();)
	{
		if (AreInputsFilled(PendingQueries[Index]))
		{
			ReadyToExecute.Add(MakeUnique<FExecutingQuery>(MoveTemp(PendingQueries[Index]), *this));
			PendingQueries.RemoveAt(Index);
		}
		else
		{
			++Index;
		}
	}
}

void FCompileSession::WakeWaitingQueries(const TArray<uint64>& FilledHandleIds)
{
	for (int32 Index = 0; Index < WaitingForDependency.Num();)
	{
		if (FilledHandleIds.Contains(WaitingForDependency[Index]->Context.WaitingOnHandleId))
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

bool FCompileSession::AreInputsFilled(const FPendingQuery& Query)
{
	for (const uint64 InputHandleId : Query.InputHandleIds)
	{
		if (GetDataItemState(InputHandleId) != EDataItemState::Finalized)
		{
			return false;
		}
	}
	return true;
}

uint64 FCompileSession::CreateDataItemSlot()
{
	DataItems.AddDefaulted();
	return static_cast<uint64>(DataItems.Num()); // index + 1, so that 0 is never a valid handle
}

void* FCompileSession::AllocateDataItem(uint64 HandleId, uint64 Size, uint64 Alignment, const FDataItemType* Type)
{
	FDataItem& DataItem = GetDataItemSlot(HandleId);
	checkf(DataItem.State == EDataItemState::Pending, TEXT("Handle %llu was allocated twice, or after it was finalized as empty."), HandleId);

	DataItem.Memory = FMemory::MallocZeroed(Size, static_cast<uint32>(Alignment));
	DataItem.Size = Size;
	DataItem.Type = Type;
	DataItem.State = EDataItemState::Allocated;
	return DataItem.Memory;
}

void FCompileSession::FinalizeDataItem(uint64 HandleId)
{
	FDataItem& DataItem = GetDataItemSlot(HandleId);
	check(DataItem.State == EDataItemState::Allocated);

	if (DataItem.Type == nullptr)
	{
		DataItem.ContentHash = FIoHash::HashBuffer(DataItem.Memory, DataItem.Size);
	}
	else
	{
		// Only the hash is kept, the blob is dropped
		const TArray64<uint8> Blob = DataItem.Type->Save(DataItem.Memory);
		DataItem.ContentHash = FIoHash::HashBuffer(Blob.GetData(), static_cast<uint64>(Blob.Num()));

		if (CVarPedanticContentHash.GetValueOnAnyThread())
		{
			TArray64<uint8> BlobAgain;
			if (!DataItem.Type->Resave(MakeMemoryView(Blob), BlobAgain))
			{
				UE_LOGF(LogVerseCompileSession, Error, "Handle %llu: the saved value could not be loaded back.", HandleId);
			}
			else
			{
				const FIoHash HashAgain = FIoHash::HashBuffer(BlobAgain.GetData(), static_cast<uint64>(BlobAgain.Num()));
				if (HashAgain != DataItem.ContentHash)
				{
					UE_LOGF(LogVerseCompileSession, Error, "Handle %llu: the value does not survive a save and load. Content hash %ls, after loading and saving again %ls.",
						HandleId, *LexToString(DataItem.ContentHash), *LexToString(HashAgain));
				}
			}
		}
	}

	DataItem.State = EDataItemState::Finalized;
}

void FCompileSession::FinalizeEmptyDataItem(uint64 HandleId)
{
	FDataItem& DataItem = GetDataItemSlot(HandleId);
	checkf(DataItem.State == EDataItemState::Pending, TEXT("Handle %llu was finalized as empty after it was allocated or finalized."), HandleId);

	DataItem.State = EDataItemState::Finalized;
	DataItem.bEmpty = true;
}

EDataItemState FCompileSession::GetDataItemState(uint64 HandleId)
{
	return GetDataItemSlot(HandleId).State;
}

void* FCompileSession::GetDataItem(uint64 HandleId)
{
	const FDataItem& DataItem = GetDataItemSlot(HandleId);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %llu was read before it was finalized."), HandleId);
	return DataItem.Memory;
}

bool FCompileSession::IsDataItemEmpty(uint64 HandleId)
{
	const FDataItem& DataItem = GetDataItemSlot(HandleId);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %llu was read before it was finalized."), HandleId);
	return DataItem.bEmpty;
}

FMemoryView FCompileSession::GetDataItemBytes(uint64 HandleId)
{
	const FDataItem& DataItem = GetDataItemSlot(HandleId);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %llu was read before it was finalized."), HandleId);
	return FMemoryView(DataItem.Memory, DataItem.Size);
}

FIoHash FCompileSession::GetDataItemContentHash(uint64 HandleId)
{
	const FDataItem& DataItem = GetDataItemSlot(HandleId);
	checkf(DataItem.State == EDataItemState::Finalized, TEXT("Handle %llu was read before it was finalized."), HandleId);
	return DataItem.ContentHash;
}

FCompileSession::FDataItem& FCompileSession::GetDataItemSlot(uint64 HandleId)
{
	check(HandleId != 0 && HandleId <= static_cast<uint64>(DataItems.Num()));
	return DataItems[static_cast<int32>(HandleId - 1)];
}

void FCompileSession::EnqueueQuery(FPendingQuery&& Query)
{
	PendingQueries.Add(MoveTemp(Query));
}
