// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContextImpl.h"
#include "CompileSession.h"
#include "Fiber.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/UniquePtr.h"

class ICompileFileSystem;

struct FExecutingQuery
{
	FExecutingQuery(FPendingQuery&& InQuery, ICompileSession& Session)
		: Query(MoveTemp(InQuery))
		, Context(Session)
		, Fiber([this]() { Query.Run(Context); })
	{
	}

	FPendingQuery Query;

	FCompileContext Context;

	FFiber Fiber;
};

class FCompileSession final : public ICompileSession
{
public:
	explicit FCompileSession(ICompileFileSystem& InFileSystem);
	virtual ~FCompileSession() override;

	FCompileSession(const FCompileSession&) = delete;
	FCompileSession& operator=(const FCompileSession&) = delete;

	virtual void Execute() override;

	virtual ICompileFileSystem& GetFileSystem() override { return FileSystem; }

	virtual uint64 CreateDataItemSlot() override;

	virtual void* AllocateDataItem(uint64 HandleId, uint64 Size, uint64 Alignment, const FDataItemType* Type) override;

	virtual void FinalizeDataItem(uint64 HandleId) override;

	virtual void FinalizeEmptyDataItem(uint64 HandleId) override;

	virtual EDataItemState GetDataItemState(uint64 HandleId) override;

	virtual void* GetDataItem(uint64 HandleId) override;

	virtual bool IsDataItemEmpty(uint64 HandleId) override;

	virtual FMemoryView GetDataItemBytes(uint64 HandleId) override;

	virtual FIoHash GetDataItemContentHash(uint64 HandleId) override;

protected:
	virtual void EnqueueQuery(FPendingQuery&& Query) override;

private:
	bool AreInputsFilled(const FPendingQuery& Query);

	// PendingQueries -> ReadyToExecute, for those with all inputs filled
	void StartReadyPendingQueries();

	// WaitingForDependency -> ReadyToExecute, for those waiting on one of the handles
	void WakeWaitingQueries(const TArray<uint64>& FilledHandleIds);

	struct FDataItem
	{
		void* Memory = nullptr;
		uint64 Size = 0;

		// Null for raw bytes
		const FDataItemType* Type = nullptr;

		EDataItemState State = EDataItemState::Pending;

		// Finalized with no value. Not the same as zero bytes.
		bool bEmpty = false;

		// Set when finalized. Zero if empty, hash of the bytes if raw, hash of the saved blob if typed.
		FIoHash ContentHash;
	};

	FDataItem& GetDataItemSlot(uint64 HandleId);

	ICompileFileSystem& FileSystem;

	/** Indexed by handle id - 1. */
	TArray<FDataItem> DataItems;

	/** Recorded but not yet run. */
	TArray<FPendingQuery> PendingQueries;

	// Suspended until WaitingOnHandleId is filled
	TArray<TUniquePtr<FExecutingQuery>> WaitingForDependency;

	// Can be resumed now
	TArray<TUniquePtr<FExecutingQuery>> ReadyToExecute;
};
