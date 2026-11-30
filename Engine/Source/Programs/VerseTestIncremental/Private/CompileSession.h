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
	Pending, // Not filled in yet
	Finalized, // Readable. Empty if it was finalized with no value.
};

enum class EQueryExecutionState : uint8
{
	NotRequested, // Never asked for
	Queued,       // Waiting for its inputs
	Executing,    // Started, running or suspended
	Completed,
};

struct FQueryRequest
{
	FIoHash BaseIdentity; // corresponds to FQueryRegistration::BaseIdentity
	FIoHash Identity; // Hash of the BaseIdentity and its input argument values
	TArray<FIoHash> InputHandleDependencies; // Handles passed as direct arguments. Must all be finalized before the query can start
	TArray64<uint8> Arguments; //The input argument data blob (TQueryArguments)
};

struct FOpenedHandle
{
	FIoHash Identity;
	FIoHash ContentHash;
};

struct FQueryResult
{
	uint32 NumHandles = 0;
	TArray<FOpenedHandle> OpenedHandles;
};

struct FExecutionRecord
{
	EQueryExecutionState State = EQueryExecutionState::Queued;

	FQueryRequest Request;
	FQueryResult Result;
};

struct FQueryCounters
{
	uint64 NumRun = 0;
	uint64 NumReusedFinished = 0;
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

	/** Pending to finalized, with a typed value. Takes ownership of Object, which must be allocated with FMemory::Malloc. */
	virtual void FinalizeDataItem(const FIoHash& Identity, void* Object, const FDataItemType* Type) = 0;

	/** Pending to finalized, with raw bytes. */
	virtual void FinalizeDataItemBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes) = 0;

	/** Pending to finalized, with no value. */
	virtual void FinalizeEmptyDataItem(const FIoHash& Identity) = 0;

	virtual EDataItemState GetDataItemState(const FIoHash& Identity) = 0;

	/** Identity of the query that fills the handle in. */
	virtual FIoHash GetDataItemProducingQuery(const FIoHash& Identity) = 0;

	/** The slot must be finalized. Null if it is empty. */
	virtual void* GetDataItem(const FIoHash& Identity) = 0;

	/** The slot must be finalized. */
	virtual bool IsDataItemEmpty(const FIoHash& Identity) = 0;

	/** The slot must be finalized and hold raw bytes, not a typed value. No bytes if it is empty. */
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
			Query.InputHandleDependencies.Add(Argument.Identity);
		}
	}
};
