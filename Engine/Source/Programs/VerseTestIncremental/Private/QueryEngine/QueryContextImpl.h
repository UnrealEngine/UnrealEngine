// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"

class FQueryContext final : public IQueryContext
{
public:
	FQueryContext(IQuerySession& InSession, const FIoHash& InQueryIdentity, const FQueryRegistration& InRegistration);
	virtual ~FQueryContext() override;

	FQueryContext(const FQueryContext&) = delete;
	FQueryContext& operator=(const FQueryContext&) = delete;

	virtual IQueryFileSystem& GetFileSystem() override;

	virtual IQuerySession& GetSession() override;

	virtual void NotifyHandleOpened(const FIoHash& Identity, const FDataItemType* ReaderType, bool bReadsContent) override;

	virtual void FinalizeHandle(const FIoHash& Identity, void* Object, const FDataItemType* Type) override;
	virtual void FinalizeHandleBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes) override;
	virtual void FinalizeHandleEmpty(const FIoHash& Identity) override;
	virtual void FinalizeHandleForward(const FIoHash& Identity, const FIoHash& Target) override;

	virtual void Suspend(const TQueryHandleUntyped& WaitingOnHandle) override;

	// Call when the query returns
	void DestroyQueryData();

	// Handles the query read, each once, in the order it first read them
	TArray<FOpenedHandle> OpenedHandles;

	// Types the query read handles as, each once
	TArray<const FDataItemType*> OpenedTypes;

	// Handles finalized or forwarded since the fiber was last resumed
	TArray<FIoHash> FilledIdentities;

	// Handle the query suspended on, zero if none
	FIoHash WaitingOnIdentity;

	// Handles the query has, by index. The first is its output.
	uint32 NumHandles = 1;

protected:
	virtual const void* GetQueryData(const FDataItemType* Type) override;
	virtual FIoHash CreateHandleIdentity() override;

private:
	// Asserts that the handle is one the query produces
	void CheckProducesHandle(const FIoHash& Identity) const;

	IQuerySession& Session;

	// Identity of the query that runs in the context
	const FIoHash QueryIdentity;

	const FQueryRegistration& Registration;

	struct FLoadedQueryData
	{
		const FDataItemType* Type = nullptr;
		void* Object = nullptr;
	};

	// What GetQueryData loaded, each type once
	TArray<FLoadedQueryData> LoadedQueryData;
};
