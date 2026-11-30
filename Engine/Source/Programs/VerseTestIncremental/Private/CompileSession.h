// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"
#include "QueryArguments.h"
#include "QueryRegistry.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"

#include <type_traits>

class ICompileContext;
class ICompileFileSystem;

enum class EDataItemState : uint8
{
	// Not filled in yet
	Pending,

	// The owning query is still writing it
	Allocated,

	// Readable. Empty if it was finalized with no value.
	Finalized,
};

enum class EQueryExecutionState : uint8
{
	// Never asked for
	NotRequested,

	// Waiting for its inputs
	Queued,

	// Started, running or suspended
	Executing,

	Completed,
};

struct FQueryRequest
{
	/** Names the query function: FQueryRegistration::BaseIdentity. */
	FIoHash BaseIdentity;

	/** Hash of the query function's base identity and its input arguments. The output handle is MakeHandleIdentity(Identity, 0). */
	FIoHash Identity;

	/** Must all be filled in before the query can run. */
	TArray<FIoHash> InputIdentities;

	/** The input arguments, as the Ness blob of a TQueryArguments. Empty if the query has no inputs. */
	TArray64<uint8> Arguments;
};

struct FOpenedHandle
{
	FIoHash Identity;

	// Of the handle's value when the query read it. Zero if it was empty.
	FIoHash ContentHash;
};

struct FQueryResult
{
	// Handles the query made. Handle I has identity MakeHandleIdentity(Request.Identity, I).
	uint32 NumHandles = 0;

	// Handles the query read, in the order it first read them. Its own handles are not listed.
	TArray<FOpenedHandle> OpenedHandles;
};

// Kept for the life of the session
struct FExecutionRecord
{
	FQueryRequest Request;

	EQueryExecutionState State = EQueryExecutionState::Queued;

	// Set when the query completes
	FQueryResult Result;
};

struct FQueryCounters
{
	// Queries that were started
	uint64 NumRun = 0;

	// Requests answered by a query that had completed
	uint64 NumReusedFinished = 0;

	// Requests answered by a query that was still queued or executing
	uint64 NumReusedInProgress = 0;

	FQueryCounters operator-(const FQueryCounters& Other) const
	{
		return FQueryCounters{NumRun - Other.NumRun, NumReusedFinished - Other.NumReusedFinished, NumReusedInProgress - Other.NumReusedInProgress};
	}
};

class ICompileSession
{
public:
	virtual ~ICompileSession() = default;

	/**
	 * Asks for the output of a query. The query's parameter after the context is its output handle, the rest are its
	 * inputs and are what is passed here. Returns the handle to read the output from.
	 * If a query with the same function and inputs was asked for before, nothing is queued. Otherwise the query is
	 * queued, to run on the next Execute().
	 */
	template <typename TOutput, typename... TInputs, typename... TArgs>
	auto RequestQuery(void (*Function)(ICompileContext&, TOutput, TInputs...), TArgs&&... Args)
	{
		static_assert(std::is_base_of_v<FOutputHandleUntyped, std::decay_t<TOutput>>, "A query's parameter after the context must be its output handle.");
		static_assert(sizeof...(TArgs) == sizeof...(TInputs), "Pass one argument per input parameter of the query.");

		const TQueryArguments<std::decay_t<TInputs>...> Arguments{{Forward<TArgs>(Args)...}};

		FQueryRequest Query;
		Query.BaseIdentity = FindQueryRegistration(Function).BaseIdentity;

		VisitTupleElements([&Query](const auto& Argument)
		{
			NoteInputHandle(Query, Argument);
		}, Arguments.Values);

		if constexpr (sizeof...(TInputs) > 0)
		{
			Query.Arguments = SaveNessBlob(Arguments);
		}

		FIoHashBuilder IdentityBuilder;
		IdentityBuilder.Update(Query.BaseIdentity.GetBytes(), sizeof(FIoHash::ByteArray));
		IdentityBuilder.Update(Query.Arguments.GetData(), static_cast<uint64>(Query.Arguments.Num()));
		Query.Identity = IdentityBuilder.Finalize();

		std::decay_t<TOutput> OutHandle;
		OutHandle.Identity = MakeHandleIdentity(Query.Identity, 0);

		if (GetQueryExecutionState(Query.Identity) != EQueryExecutionState::NotRequested)
		{
			CountReusedRequest(Query.Identity);
		}
		else
		{
			EnqueueQuery(MoveTemp(Query));
		}

		return ToReadHandle(OutHandle);
	}

	virtual void Execute() = 0;

	virtual ICompileFileSystem& GetFileSystem() = 0;

	virtual EQueryExecutionState GetQueryExecutionState(const FIoHash& QueryIdentity) = 0;

	/** Totals since the session was created. */
	virtual FQueryCounters GetQueryCounters() const = 0;

	/** A request found a query that was asked for before. */
	virtual void CountReusedRequest(const FIoHash& QueryIdentity) = 0;

	/** Type is null for raw bytes. */
	virtual void* AllocateDataItem(const FIoHash& Identity, uint64 Size, uint64 Alignment, const FDataItemType* Type) = 0;

	virtual void FinalizeDataItem(const FIoHash& Identity) = 0;

	/** Pending to finalized, with no value. */
	virtual void FinalizeEmptyDataItem(const FIoHash& Identity) = 0;

	virtual EDataItemState GetDataItemState(const FIoHash& Identity) = 0;

	/** The slot must be finalized. Null if it is empty. */
	virtual void* GetDataItem(const FIoHash& Identity) = 0;

	/** The slot must be finalized. */
	virtual bool IsDataItemEmpty(const FIoHash& Identity) = 0;

	/** The slot must be finalized. No bytes if it is empty. */
	virtual FMemoryView GetDataItemBytes(const FIoHash& Identity) = 0;

	/** The slot must be finalized. Zero if it is empty. */
	virtual FIoHash GetDataItemContentHash(const FIoHash& Identity) = 0;

protected:
	/** Makes the execution record of the query, queues it, and creates the slot of its output. */
	virtual void EnqueueQuery(FQueryRequest&& Query) = 0;

private:
	// A handle passed directly as an argument must be filled in before the query runs.
	template <typename TArgument>
	static void NoteInputHandle(FQueryRequest& Query, const TArgument& Argument)
	{
		if constexpr (std::is_base_of_v<TCompileHandleUntyped, TArgument>)
		{
			check(!Argument.Identity.IsZero());
			Query.InputIdentities.Add(Argument.Identity);
		}
	}
};
