// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileHandle.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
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
	/** The slot the query fills in. */
	uint64 OutputHandleId = 0;

	/** Must all be filled in before the query can run. */
	TArray<uint64> InputHandleIds;

	/** Calls the query function with its recorded arguments. */
	TUniqueFunction<void(ICompileContext&)> Run;
};

class ICompileSession
{
public:
	virtual ~ICompileSession() = default;

	template <typename T>
	TOutputHandle<T> CreateOutputHandle()
	{
		TOutputHandle<T> OutHandle;
		OutHandle.HandleId = CreateDataItemSlot();
		return OutHandle;
	}

	template <typename TOut, typename... TParams, typename... TArgs>
	TCompileHandle<TOut> ExecuteEntrypoint(void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TArgs&&... Args)
	{
		TOutputHandle<TOut> OutHandle = CreateOutputHandle<TOut>();
		RecordQuery(Function, OutHandle, Forward<TArgs>(Args)...);
		return OutHandle;
	}

	// For a query that outputs raw bytes
	template <typename... TParams, typename... TArgs>
	TCompileHandleUntyped ExecuteEntrypoint(void (*Function)(ICompileContext&, FOutputHandleUntyped, TParams...), TArgs&&... Args)
	{
		FOutputHandleUntyped OutHandle = CreateOutputHandleUntyped();
		RecordQuery(Function, OutHandle, Forward<TArgs>(Args)...);
		return OutHandle;
	}

	template <typename TOut, typename... TParams, typename... TArgs>
	void RecordQuery(void (*Function)(ICompileContext&, TOutputHandle<TOut>, TParams...), TOutputHandle<TOut> OutHandle, TArgs&&... Args)
	{
		RecordQueryWithHandle(Function, OutHandle, Forward<TArgs>(Args)...);
	}

	template <typename... TParams, typename... TArgs>
	void RecordQuery(void (*Function)(ICompileContext&, FOutputHandleUntyped, TParams...), FOutputHandleUntyped OutHandle, TArgs&&... Args)
	{
		RecordQueryWithHandle(Function, OutHandle, Forward<TArgs>(Args)...);
	}

	FOutputHandleUntyped CreateOutputHandleUntyped()
	{
		FOutputHandleUntyped OutHandle;
		OutHandle.HandleId = CreateDataItemSlot();
		return OutHandle;
	}

	virtual void Execute() = 0;

	virtual ICompileFileSystem& GetFileSystem() = 0;

	virtual uint64 CreateDataItemSlot() = 0;

	/** Type is null for raw bytes. */
	virtual void* AllocateDataItem(uint64 HandleId, uint64 Size, uint64 Alignment, const FDataItemType* Type) = 0;

	virtual void FinalizeDataItem(uint64 HandleId) = 0;

	/** Pending to finalized, with no value. */
	virtual void FinalizeEmptyDataItem(uint64 HandleId) = 0;

	virtual EDataItemState GetDataItemState(uint64 HandleId) = 0;

	/** The slot must be finalized. Null if it is empty. */
	virtual void* GetDataItem(uint64 HandleId) = 0;

	/** The slot must be finalized. */
	virtual bool IsDataItemEmpty(uint64 HandleId) = 0;

	/** The slot must be finalized. No bytes if it is empty. */
	virtual FMemoryView GetDataItemBytes(uint64 HandleId) = 0;

	/** The slot must be finalized. Zero if it is empty. */
	virtual FIoHash GetDataItemContentHash(uint64 HandleId) = 0;

protected:
	virtual void EnqueueQuery(FPendingQuery&& Query) = 0;

private:
	// Shared by the RecordQuery overloads
	template <typename TOutHandle, typename... TParams, typename... TArgs>
	void RecordQueryWithHandle(void (*Function)(ICompileContext&, TOutHandle, TParams...), TOutHandle OutHandle, TArgs&&... Args)
	{
		TTuple<std::decay_t<TParams>...> Arguments(Forward<TArgs>(Args)...);

		FPendingQuery Query;
		Query.OutputHandleId = OutHandle.HandleId;
		Arguments.ApplyAfter([&Query](const auto&... Argument)
		{
			(AddInputHandle(Query, Argument), ...);
		});

		Query.Run = [Function, OutHandle, Arguments = MoveTemp(Arguments)](ICompileContext& Context)
		{
			Arguments.ApplyAfter(Function, Context, OutHandle);
		};

		EnqueueQuery(MoveTemp(Query));
	}

	template <typename TArgument>
	static void AddInputHandle(FPendingQuery& Query, const TArgument& Argument)
	{
		if constexpr (std::is_base_of_v<TCompileHandleUntyped, TArgument>)
		{
			Query.InputHandleIds.Add(Argument.HandleId);
		}
	}
};
