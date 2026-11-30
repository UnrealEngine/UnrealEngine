// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryInvalidation.h"

#include "CompileHandle.h"
#include "CompileSession.h"
#include "CompileSessionImpl.h"
#include "QueryRegistry.h"

#include "Containers/Array.h"
#include "Misc/AssertionMacros.h"

static void ClearHandles(const FExecutionRecord& Record, TMap<FIoHash, FHandleEntry>& Handles)
{
	for (uint32 Index = 0; Index < Record.Result.NumHandles; ++Index)
	{
		FHandleEntry& Handle = Handles.FindChecked(MakeHandleIdentity(Record.Request.Identity, Index));
		check(Handle.Object == nullptr);
		Handle.State = EDataItemState::Pending;
		Handle.ContentHash = FIoHash();
	}
}

void InvalidateQueries(TMap<FIoHash, TUniquePtr<FExecutionRecord>>& ExecutionRecords, TMap<FIoHash, FHandleEntry>& Handles)
{
	// Handle identity to the completed queries that opened it
	TMap<FIoHash, TArray<FExecutionRecord*>> Openers;

	// Invalidated queries whose openers are still to be marked
	TArray<FExecutionRecord*> ToSpread;

	for (const TPair<FIoHash, TUniquePtr<FExecutionRecord>>& Pair : ExecutionRecords)
	{
		FExecutionRecord& Record = *Pair.Value;

		// A query left stale or suspect by an earlier build is already cleared, and so is everything that opened it.
		if (Record.State != EQueryExecutionState::Completed)
		{
			continue;
		}

		for (const FOpenedHandle& Opened : Record.Result.OpenedHandles)
		{
			Openers.FindOrAdd(Opened.Identity).Add(&Record);
		}

		const FQueryRegistration* Registration = FindQueryRegistrationByBaseIdentity(Record.Request.BaseIdentity);
		check(Registration != nullptr);
		if (Registration->Validation == EQueryValidation::External)
		{
			Record.State = EQueryExecutionState::Stale;
			ToSpread.Add(&Record);
		}
	}

	while (!ToSpread.IsEmpty())
	{
		FExecutionRecord& Record = *ToSpread.Pop();

		for (uint32 Index = 0; Index < Record.Result.NumHandles; ++Index)
		{
			const TArray<FExecutionRecord*>* HandleOpeners = Openers.Find(MakeHandleIdentity(Record.Request.Identity, Index));
			if (HandleOpeners == nullptr)
			{
				continue;
			}

			for (FExecutionRecord* Opener : *HandleOpeners)
			{
				if (Opener->State == EQueryExecutionState::Completed)
				{
					Opener->State = EQueryExecutionState::Suspect;
					ToSpread.Add(Opener);
				}
			}
		}

		ClearHandles(Record, Handles);

		// Only a suspect query keeps its result, to compare against.
		if (Record.State == EQueryExecutionState::Stale)
		{
			Record.Result = FQueryResult();
		}
	}
}
