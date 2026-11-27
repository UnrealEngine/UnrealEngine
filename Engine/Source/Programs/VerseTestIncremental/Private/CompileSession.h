// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"
#include "QueryRegistry.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMemory.h"
#include "HAL/UnrealMemory.h"
#include "Memory/MemoryView.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/Function.h"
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

struct FPendingQuery
{
	/** Name and version of the query function. */
	const FQueryInfo* Info = nullptr;

	/** Hash of the query function's base identity and its arguments. Also names the slot the query fills in. */
	FIoHash Identity;

	/** Must all be filled in before the query can run. */
	TArray<FIoHash> InputIdentities;

	/** The arguments, saved. One entry per argument, each starting on an 8 byte boundary. */
	TArray64<uint8> Arguments;

	/** Loads the saved arguments and calls the query function with them. They are destroyed when it returns. */
	TUniqueFunction<void(ICompileContext&, FMemoryView)> Run;
};

struct FQueryCounters
{
	// Queries that were started
	uint64 NumRun = 0;

	// Requests answered by a data item that was already finalized
	uint64 NumReusedFinished = 0;

	// Requests answered by a data item whose query was still queued or running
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
	 * Asks for the output of a query. If a query with the same function and arguments was asked for before, its handle
	 * is returned and nothing is queued. Otherwise the query is queued, to run on the next Execute().
	 */
	template <typename TOut, typename... TParams, typename... TArgs>
	TCompileHandle<TOut> RequestQuery(void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TArgs&&... Args)
	{
		TOutputHandle<TOut> OutHandle;
		OutHandle.Identity = FindOrRecordQuery<TOutputHandle<TOut>>(Function, Forward<TArgs>(Args)...);
		return OutHandle;
	}

	// For a query that outputs raw bytes
	template <typename... TParams, typename... TArgs>
	TCompileHandleUntyped RequestQuery(void (*Function)(ICompileContext&, FOutputHandleUntyped, TParams...), TArgs&&... Args)
	{
		FOutputHandleUntyped OutHandle;
		OutHandle.Identity = FindOrRecordQuery<FOutputHandleUntyped>(Function, Forward<TArgs>(Args)...);
		return OutHandle;
	}

	virtual void Execute() = 0;

	virtual ICompileFileSystem& GetFileSystem() = 0;

	/** Whether the query with this identity was ever asked for. */
	virtual bool HasDataItem(const FIoHash& Identity) = 0;

	/** A new pending slot, to be filled by the query with this identity. */
	virtual void CreateDataItemSlot(const FIoHash& Identity) = 0;

	/** Totals since the session was created. */
	virtual FQueryCounters GetQueryCounters() const = 0;

	/** A request found an existing data item. */
	virtual void CountReusedRequest(const FIoHash& Identity) = 0;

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
	virtual void EnqueueQuery(FPendingQuery&& Query) = 0;

private:
	// Returns the identity of the query, queueing it first if this is the first time it is asked for.
	template <typename TOutHandle, typename... TParams, typename... TArgs>
	FIoHash FindOrRecordQuery(void (*Function)(ICompileContext&, TOutHandle, TParams...), TArgs&&... Args)
	{
		TTuple<std::decay_t<TParams>...> Arguments(Forward<TArgs>(Args)...);

		FPendingQuery Query;
		Query.Info = &FindQueryInfo(Function);

		FIoHashBuilder IdentityBuilder;
		IdentityBuilder.Update(Query.Info->BaseIdentity.GetBytes(), sizeof(FIoHash::ByteArray));
		VisitTupleElements([this, &Query, &IdentityBuilder](const auto& Argument)
		{
			SaveArgument(Query, IdentityBuilder, Argument);
		}, Arguments);
		Query.Identity = IdentityBuilder.Finalize();

		if (HasDataItem(Query.Identity))
		{
			CountReusedRequest(Query.Identity);
			return Query.Identity;
		}

		CreateDataItemSlot(Query.Identity);

		TOutHandle OutHandle;
		OutHandle.Identity = Query.Identity;

		Query.Run = [this, Function, OutHandle](ICompileContext& Context, FMemoryView SavedArguments)
		{
			// The arguments only exist as values while the query runs
			TTuple<std::decay_t<TParams>...> LoadedArguments;
			uint64 Offset = 0;
			VisitTupleElements([this, &SavedArguments, &Offset](auto& Argument)
			{
				LoadArgument(SavedArguments, Offset, Argument);
			}, LoadedArguments);

			LoadedArguments.ApplyAfter(Function, Context, OutHandle);
		};

		EnqueueQuery(MoveTemp(Query));
		return OutHandle.Identity;
	}

	// Appends one argument to the query's saved arguments and to its identity.
	// A handle argument is saved as its identity, and counts in the query's identity by that, never by its content. Any other argument is saved as a Ness blob, and counts by the hash of that blob.
	template <typename TArgument>
	void SaveArgument(FPendingQuery& Query, FIoHashBuilder& IdentityBuilder, const TArgument& Argument)
	{
		Query.Arguments.AddZeroed(Align(Query.Arguments.Num(), 8) - Query.Arguments.Num());

		FIoHash ArgumentHash;
		if constexpr (std::is_base_of_v<TCompileHandleUntyped, TArgument>)
		{
			check(!Argument.Identity.IsZero());
			Query.InputIdentities.Add(Argument.Identity);
			ArgumentHash = Argument.Identity;
			Query.Arguments.Append(ArgumentHash.GetBytes(), sizeof(FIoHash::ByteArray));
		}
		else
		{
			const TArray64<uint8> Blob = SaveNessBlob(Argument);
			ArgumentHash = FIoHash::HashBuffer(Blob.GetData(), static_cast<uint64>(Blob.Num()));

			const uint64 BlobSize = static_cast<uint64>(Blob.Num());
			Query.Arguments.Append(reinterpret_cast<const uint8*>(&BlobSize), sizeof(uint64));
			Query.Arguments.Append(Blob);
		}
		IdentityBuilder.Update(ArgumentHash.GetBytes(), sizeof(FIoHash::ByteArray));
	}

	// Reads back what SaveArgument wrote. Offset is advanced past the argument.
	template <typename TArgument>
	void LoadArgument(FMemoryView SavedArguments, uint64& Offset, TArgument& OutArgument)
	{
		Offset = Align(Offset, 8);
		const void* Entry = SavedArguments.RightChop(Offset).GetData();

		if constexpr (std::is_base_of_v<TCompileHandleUntyped, TArgument>)
		{
			FMemory::Memcpy(OutArgument.Identity.GetBytes(), Entry, sizeof(FIoHash::ByteArray));
			Offset += sizeof(FIoHash::ByteArray);
			check(HasDataItem(OutArgument.Identity));
		}
		else
		{
			const uint64 BlobSize = FPlatformMemory::ReadUnaligned<uint64>(Entry);
			Offset += sizeof(uint64);

			const bool bLoaded = LoadNessBlob(SavedArguments.Mid(Offset, BlobSize), OutArgument);
			check(bLoaded);
			Offset += BlobSize;
		}
	}
};
