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
	while (!PendingQueries.IsEmpty())
	{
		const int32 ReadyIndex = PendingQueries.IndexOfByPredicate([this](const FPendingQuery& Query) { return AreInputsFilled(Query); });
		checkf(ReadyIndex != INDEX_NONE, TEXT("%d queries are pending and none can run: each waits for an input that nothing fills in."), PendingQueries.Num());

		// Removed before it runs: a running query can add to PendingQueries.
		FPendingQuery Query = MoveTemp(PendingQueries[ReadyIndex]);
		PendingQueries.RemoveAt(ReadyIndex);

		FCompileContext Context(*this);
		TGuardValue<ICompileContext*> CurrentContextGuard(GCurrentCompileContext, &Context);
		Query.Run(Context);

		checkf(GetDataItem(Query.OutputHandleId) != nullptr, TEXT("A query returned without allocating its output."));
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
