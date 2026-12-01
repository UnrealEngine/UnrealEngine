// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileSessionImpl.h"

#include "CompileContextImpl.h"
#include "QueryInvalidation.h"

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

	DestroyLiveObjects();
}

void FCompileSession::DestroyLiveObjects()
{
	for (TPair<FIoHash, FHandleEntry>& Handle : Handles)
	{
		if (Handle.Value.Object != nullptr)
		{
			Handle.Value.Type->Destroy(Handle.Value.Object);
			FMemory::Free(Handle.Value.Object);
			Handle.Value.Object = nullptr;
		}
	}
}

void FCompileSession::BeginSession()
{
	check(SuspectChecks.IsEmpty() && PendingQueries.IsEmpty() && WaitingForDependency.IsEmpty() && ReadyToExecute.IsEmpty());

	DestroyLiveObjects();
	InvalidateQueries(ExecutionRecords, Handles, SchemaTypes);
}

void FCompileSession::Execute(const TCompileHandleUntyped& Target)
{
	check(!Target.Identity.IsZero());
	RequestHandle(Target.Identity);

	AdvanceSuspectChecks();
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
			Executing->Record.State = EQueryExecutionState::Completed;
			++QueryCounters.NumRun;

			FQueryResult& Result = Executing->Record.Result;
			Result = FQueryResult();
			Result.NumHandles = Executing->Context.NumHandles;

			for (uint32 Index = 0; Index < Result.NumHandles; ++Index)
			{
				const FIoHash OwnIdentity = MakeHandleIdentity(Executing->Record.Request.Identity, Index);

				// A forwarded handle may not have a value yet.
				const FIoHash ForwardedTo = GetDataItemForward(OwnIdentity);
				const bool bBound = !ForwardedTo.IsZero() || GetDataItemState(OwnIdentity) == EDataItemState::Finalized;
				if (!bBound)
				{
					// Logged first: a failed check prints nothing in this host.
					const FQueryRegistration* Registration = FindQueryRegistrationByBaseIdentity(Executing->Record.Request.BaseIdentity);
					UE_LOGF(LogVerseCompileSession, Error, "Query %hs returned without finalizing or forwarding its handle %u, %ls.",
						Registration != nullptr ? Registration->Name : "<unregistered>", Index, *LexToString(OwnIdentity));
				}
				check(bBound);

				Result.HandleForwards.Add(ForwardedTo);
				Result.HandleContentHashes.Add(ForwardedTo.IsZero() ? GetDataItemContentHash(OwnIdentity) : FIoHash());
				Executing->Context.OpenedHandles.RemoveAll([&OwnIdentity](const FOpenedHandle& Opened) { return Opened.Identity == OwnIdentity; });
			}
			Result.OpenedHandles = MoveTemp(Executing->Context.OpenedHandles);

			for (const FDataItemType* Type : Executing->Context.OpenedTypes)
			{
				const FOpenedSchema& Opened = Result.OpenedSchemas.Add_GetRef(FOpenedSchema{Type->GetTypeName(), Type->GetSchemaHash()});
				SchemaTypes.Add(Opened.TypeName, Type);
			}
		}

		if (!Executing->Fiber.IsFinished())
		{
			checkf(!Executing->Context.WaitingOnIdentity.IsZero(), TEXT("A query suspended without a handle to wait on."));

			// The query may have got the handle from a result it opened, with nothing asking for the query that produces it.
			RequestHandle(Executing->Context.WaitingOnIdentity);
		}

		WakeWaitingQueries(Executing->Context.FilledIdentities);
		AdvanceSuspectChecks();
		StartReadyPendingQueries();

		if (!Executing->Fiber.IsFinished())
		{
			// A suspect check that completed just now may have bound the handle already.
			const bool bFinalized = GetDataItemState(Executing->Context.WaitingOnIdentity) == EDataItemState::Finalized;
			(bFinalized ? ReadyToExecute : WaitingForDependency).Add(MoveTemp(Executing));
		}
	}

	checkf(SuspectChecks.IsEmpty() && PendingQueries.IsEmpty() && WaitingForDependency.IsEmpty(), TEXT("%d checked, %d pending and %d suspended queries, and none can go on: each waits for a handle that nothing fills in."), SuspectChecks.Num(), PendingQueries.Num(), WaitingForDependency.Num());
	check(GetDataItemState(Target.Identity) == EDataItemState::Finalized);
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

void FCompileSession::CreateDataItem(const FIoHash& Identity, const FIoHash& ProducingQuery)
{
	if (const FHandleEntry* Existing = Handles.Find(Identity))
	{
		// The query ran before and made this handle then. Invalidation cleared it.
		check(Existing->ProducingQuery == ProducingQuery && Existing->State == EDataItemState::Pending);
		return;
	}

	CreateHandle(Identity, ProducingQuery);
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

	FHandleEntry& Handle = GetUnboundHandleEntry(Identity);

	Handle.Type = Type;
	Handle.SchemaHash = Type->GetSchemaHash();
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
	FHandleEntry& Handle = GetUnboundHandleEntry(Identity);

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
	FHandleEntry& Handle = GetUnboundHandleEntry(Identity);

	Handle.State = EDataItemState::Finalized;
}

void FCompileSession::ForwardDataItem(const FIoHash& Identity, const FIoHash& Target)
{
	FHandleEntry& Handle = GetUnboundHandleEntry(Identity);

	for (FIoHash Link = Target; !Link.IsZero(); Link = GetHandleEntry(Link).ForwardedTo)
	{
		checkf(Link != Identity, TEXT("Handle %ls was forwarded to itself, through %ls."), *LexToString(Identity), *LexToString(Target));
	}

	Handle.ForwardedTo = Target;
}

FIoHash FCompileSession::GetDataItemForward(const FIoHash& Identity)
{
	return GetHandleEntry(Identity).ForwardedTo;
}

EDataItemState FCompileSession::GetDataItemState(const FIoHash& Identity)
{
	return GetForwardedHandleEntry(Identity).State;
}

FIoHash FCompileSession::GetDataItemProducingQuery(const FIoHash& Identity)
{
	return GetHandleEntry(Identity).ProducingQuery;
}

void* FCompileSession::GetDataItem(const FIoHash& Identity)
{
	FHandleEntry& Handle = GetFinalizedHandleEntry(Identity);
	if (Handle.ContentHash.IsZero())
	{
		return nullptr;
	}

	TArray64<uint8>& Content = Contents.FindChecked(Handle.ContentHash);
	if (Handle.Type == nullptr)
	{
		return Content.GetData();
	}

	if (Handle.Object == nullptr)
	{
		const bool bSchemaCurrent = Handle.SchemaHash == Handle.Type->GetSchemaHash();
		if (!bSchemaCurrent)
		{
			// Logged first: a failed check prints nothing in this host.
			UE_LOGF(LogVerseCompileSession, Error, "Handle %ls: the value was saved with another schema of %ls.", *LexToString(Identity), *Handle.Type->GetTypeName());
		}
		check(bSchemaCurrent);

		Handle.Object = Handle.Type->Load(MakeMemoryView(Content));
		if (Handle.Object == nullptr)
		{
			// Logged first: a failed check prints nothing in this host.
			UE_LOGF(LogVerseCompileSession, Error, "Handle %ls: the saved value could not be loaded.", *LexToString(Identity));
		}
		check(Handle.Object != nullptr);
	}
	return Handle.Object;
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

FHandleEntry& FCompileSession::GetHandleEntry(const FIoHash& Identity)
{
	FHandleEntry* Handle = Handles.Find(Identity);
	checkf(Handle != nullptr, TEXT("Handle %ls does not exist."), *LexToString(Identity));
	return *Handle;
}

FHandleEntry& FCompileSession::GetUnboundHandleEntry(const FIoHash& Identity)
{
	FHandleEntry& Handle = GetHandleEntry(Identity);
	checkf(Handle.State == EDataItemState::Pending && Handle.ForwardedTo.IsZero(), TEXT("Handle %ls was finalized or forwarded twice."), *LexToString(Identity));
	return Handle;
}

FHandleEntry& FCompileSession::GetForwardedHandleEntry(const FIoHash& Identity)
{
	FHandleEntry* Handle = &GetHandleEntry(Identity);
	while (!Handle->ForwardedTo.IsZero())
	{
		Handle = &GetHandleEntry(Handle->ForwardedTo);
	}
	return *Handle;
}

FHandleEntry& FCompileSession::GetFinalizedHandleEntry(const FIoHash& Identity)
{
	FHandleEntry& Handle = GetForwardedHandleEntry(Identity);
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

	// An input may be forwarded, by a query that is still complete, to a handle whose query is not.
	for (const FIoHash& InputIdentity : Record->Request.InputHandleDependencies)
	{
		RequestHandle(InputIdentity);
	}
}

void FCompileSession::RequeueQuery(const FIoHash& QueryIdentity)
{
	FExecutionRecord& Record = *ExecutionRecords.FindChecked(QueryIdentity);
	if (Record.State == EQueryExecutionState::Stale)
	{
		QueueToRun(Record);
	}
	else
	{
		check(Record.State == EQueryExecutionState::Suspect);
		Record.State = EQueryExecutionState::Checking;
		SuspectChecks.Add(FSuspectCheck{&Record});
	}
}

void FCompileSession::QueueToRun(FExecutionRecord& Record)
{
	Record.State = EQueryExecutionState::Queued;
	PendingQueries.Add(&Record);

	for (const FIoHash& InputIdentity : Record.Request.InputHandleDependencies)
	{
		RequestHandle(InputIdentity);
	}
}

void FCompileSession::RequestHandle(const FIoHash& HandleIdentity)
{
	for (FIoHash Link = HandleIdentity; !Link.IsZero(); Link = GetHandleEntry(Link).ForwardedTo)
	{
		const FIoHash ProducingQuery = GetHandleEntry(Link).ProducingQuery;
		const EQueryExecutionState State = GetQueryExecutionState(ProducingQuery);
		if (State == EQueryExecutionState::Stale || State == EQueryExecutionState::Suspect)
		{
			RequeueQuery(ProducingQuery);
		}
	}
}

void FCompileSession::AdvanceSuspectChecks()
{
	// A check that completes finalizes handles that others may be stopped at, so go round until none completes.
	bool bCompletedAny = true;
	while (bCompletedAny)
	{
		bCompletedAny = false;

		// Requesting a handle can add a check, so SuspectChecks may grow inside the loop.
		for (int32 Index = 0; Index < SuspectChecks.Num();)
		{
			FExecutionRecord& Record = *SuspectChecks[Index].Record;
			const FQueryResult& Result = Record.Result;

			bool bWaiting = false;
			bool bChanged = false;
			int32 NumOpensChecked = SuspectChecks[Index].NumOpensChecked;
			for (; NumOpensChecked < Result.OpenedHandles.Num(); ++NumOpensChecked)
			{
				const FOpenedHandle& Opened = Result.OpenedHandles[NumOpensChecked];
				RequestHandle(Opened.Identity);

				const FHandleEntry& Handle = GetForwardedHandleEntry(Opened.Identity);
				if (Handle.State != EDataItemState::Finalized)
				{
					bWaiting = true;
					break;
				}
				if (Handle.ContentHash != Opened.ContentHash)
				{
					bChanged = true;
					break;
				}
			}

			if (bWaiting)
			{
				SuspectChecks[Index].NumOpensChecked = NumOpensChecked;
				++Index;
				continue;
			}

			SuspectChecks.RemoveAt(Index);

			if (bChanged)
			{
				Record.Result = FQueryResult();
				QueueToRun(Record);
				continue;
			}

			// Nothing is loaded: the handles are bound to content that is already stored, or forwarded as they were.
			TArray<FIoHash> BoundIdentities;
			for (uint32 HandleIndex = 0; HandleIndex < Result.NumHandles; ++HandleIndex)
			{
				const FIoHash Identity = MakeHandleIdentity(Record.Request.Identity, HandleIndex);
				FHandleEntry& Handle = GetHandleEntry(Identity);
				check(Handle.State == EDataItemState::Pending && Handle.ForwardedTo.IsZero());

				if (Result.HandleForwards[HandleIndex].IsZero())
				{
					Handle.ContentHash = Result.HandleContentHashes[HandleIndex];
					Handle.State = EDataItemState::Finalized;
				}
				else
				{
					Handle.ForwardedTo = Result.HandleForwards[HandleIndex];
				}
				BoundIdentities.Add(Identity);
			}

			Record.State = EQueryExecutionState::Completed;
			++QueryCounters.NumRevalidated;
			WakeWaitingQueries(BoundIdentities);
			bCompletedAny = true;
		}
	}
}
