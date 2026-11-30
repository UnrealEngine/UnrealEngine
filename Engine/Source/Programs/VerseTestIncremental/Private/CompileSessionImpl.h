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
		, Context(Session, InRecord.Request.Identity)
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

	virtual void FinalizeDataItem(const FIoHash& Identity, void* Object, const FDataItemType* Type) override;
	virtual void FinalizeDataItemBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes) override;
	virtual void FinalizeEmptyDataItem(const FIoHash& Identity) override;

	virtual EDataItemState GetDataItemState(const FIoHash& Identity) override;
	virtual FIoHash GetDataItemProducingQuery(const FIoHash& Identity) override;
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

	struct FHandleEntry
	{
		EDataItemState State = EDataItemState::Pending;

		FIoHash ProducingQuery;
		FIoHash ContentHash; // zero until finalized

		const FDataItemType* Type = nullptr;
		void* Object = nullptr; // The cached deserialized value
	};

	void CreateHandle(const FIoHash& Identity, const FIoHash& ProducingQuery);
	FHandleEntry& GetHandleEntry(const FIoHash& Identity);
	FHandleEntry& GetFinalizedHandleEntry(const FIoHash& Identity);

	// Pending to finalized. Bytes go to Contents unless their hash is already there.
	void FinalizeWithContent(FHandleEntry& Handle, TArray64<uint8>&& Bytes);

	ICompileFileSystem& FileSystem;

	FQueryCounters QueryCounters;

	TMap<FIoHash, TUniquePtr<FExecutionRecord>> ExecutionRecords;
	TMap<FIoHash, FHandleEntry> Handles;
	TMap<FIoHash, TArray64<uint8>> Contents;

	TArray<FExecutionRecord*> PendingQueries;
	TArray<TUniquePtr<FExecutingQuery>> WaitingForDependency;
	TArray<TUniquePtr<FExecutingQuery>> ReadyToExecute;
};
