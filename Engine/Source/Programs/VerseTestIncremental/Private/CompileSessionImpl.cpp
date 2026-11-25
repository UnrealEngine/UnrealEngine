// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileSessionImpl.h"

#include "CompileContextImpl.h"

#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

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
		if (DataItem.Memory != nullptr)
		{
			DataItem.Destroy(DataItem.Memory);
			FMemory::Free(DataItem.Memory);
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

		Executing->Context.WaitingOnHandleId = 0;
		Executing->Context.FilledHandleIds.Reset();

		{
			TGuardValue<ICompileContext*> CurrentContextGuard(GCurrentCompileContext, &Executing->Context);
			Executing->Fiber.Resume();
		}

		WakeWaitingQueries(Executing->Context.FilledHandleIds);
		StartReadyPendingQueries();

		if (!Executing->Fiber.IsFinished())
		{
			checkf(Executing->Context.WaitingOnHandleId != 0, TEXT("A query suspended without a handle to wait on."));
			checkf(GetDataItem(Executing->Context.WaitingOnHandleId) == nullptr, TEXT("A query suspended on a handle that is already filled."));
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
		if (GetDataItem(InputHandleId) == nullptr)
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

void* FCompileSession::AllocateDataItem(uint64 HandleId, uint64 Size, uint64 Alignment, void (*Destroy)(void*))
{
	check(HandleId != 0 && HandleId <= static_cast<uint64>(DataItems.Num()));
	FDataItem& DataItem = DataItems[static_cast<int32>(HandleId - 1)];
	check(DataItem.Memory == nullptr);

	DataItem.Memory = FMemory::MallocZeroed(Size, static_cast<uint32>(Alignment));
	DataItem.Destroy = Destroy;
	return DataItem.Memory;
}

void* FCompileSession::GetDataItem(uint64 HandleId)
{
	check(HandleId != 0 && HandleId <= static_cast<uint64>(DataItems.Num()));
	return DataItems[static_cast<int32>(HandleId - 1)].Memory;
}

void FCompileSession::EnqueueQuery(FPendingQuery&& Query)
{
	PendingQueries.Add(MoveTemp(Query));
}
