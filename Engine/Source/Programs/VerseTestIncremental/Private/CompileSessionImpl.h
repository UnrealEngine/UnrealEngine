// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContextImpl.h"
#include "CompileSession.h"
#include "Fiber.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Templates/UniquePtr.h"

class ICompileFileSystem;

struct FExecutingQuery
{
	FExecutingQuery(FExecutionRecord& InRecord, ICompileSession& Session)
		: Record(InRecord)
		, Context(Session)
		, Fiber([this]() { Run(); })
	{
	}

	void Run()
	{
		const FQueryRegistration* Registration = FindQueryRegistrationByBaseIdentity(Record.Request.BaseIdentity);
		check(Registration != nullptr);
		Registration->Invoke(Registration->Function, Context, Record.Request.Identity, MakeMemoryView(Record.Request.Arguments));
	}

	FExecutionRecord& Record;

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

	virtual EQueryExecutionState GetQueryExecutionState(const FIoHash& QueryIdentity) override;

	virtual FQueryCounters GetQueryCounters() const override { return QueryCounters; }

	virtual void CountReusedRequest(const FIoHash& QueryIdentity) override;

	virtual void* AllocateDataItem(const FIoHash& Identity, uint64 Size, uint64 Alignment, const FDataItemType* Type) override;

	virtual void FinalizeDataItem(const FIoHash& Identity) override;

	virtual void FinalizeEmptyDataItem(const FIoHash& Identity) override;

	virtual EDataItemState GetDataItemState(const FIoHash& Identity) override;

	virtual void* GetDataItem(const FIoHash& Identity) override;

	virtual bool IsDataItemEmpty(const FIoHash& Identity) override;

	virtual FMemoryView GetDataItemBytes(const FIoHash& Identity) override;

	virtual FIoHash GetDataItemContentHash(const FIoHash& Identity) override;

protected:
	virtual void EnqueueQuery(FQueryRequest&& Query) override;

private:
	bool AreInputsFilled(const FQueryRequest& Request);

	// PendingQueries -> ReadyToExecute, for those with all inputs filled
	void StartReadyPendingQueries();

	// WaitingForDependency -> ReadyToExecute, for those waiting on one of the handles
	void WakeWaitingQueries(const TArray<FIoHash>& FilledIdentities);

	struct FDataItem
	{
		// Identity of the handle
		FIoHash Identity;

		void* Memory = nullptr;
		uint64 Size = 0;

		// Null for raw bytes
		const FDataItemType* Type = nullptr;

		// Saved form of a typed value, set when finalized. Unused for raw bytes.
		TArray64<uint8> SavedBlob;

		EDataItemState State = EDataItemState::Pending;

		// Finalized with no value. Not the same as zero bytes.
		bool bEmpty = false;

		// Set when finalized. Zero if empty, hash of the bytes if raw, hash of the saved blob if typed.
		FIoHash ContentHash;
	};

	// A new pending slot
	void CreateDataItemSlot(const FIoHash& Identity);

	FDataItem& GetDataItemSlot(const FIoHash& Identity);

	ICompileFileSystem& FileSystem;

	FQueryCounters QueryCounters;

	// One per query ever asked for, by the query's identity
	TMap<FIoHash, TUniquePtr<FExecutionRecord>> ExecutionRecords;

	/** In the order the slots were created. */
	TArray<FDataItem> DataItems;

	/** Index into DataItems of each slot, by the identity of its handle. */
	TMap<FIoHash, int32> DataItemIndices;

	/** Queued, not yet started. */
	TArray<FExecutionRecord*> PendingQueries;

	// Suspended until WaitingOnIdentity is filled
	TArray<TUniquePtr<FExecutingQuery>> WaitingForDependency;

	// Can be resumed now
	TArray<TUniquePtr<FExecutingQuery>> ReadyToExecute;
};
