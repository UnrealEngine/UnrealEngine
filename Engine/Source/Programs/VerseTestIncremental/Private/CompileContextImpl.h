// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"

#include "Containers/Array.h"

class FCompileContext final : public ICompileContext
{
public:
	FCompileContext(ICompileSession& InSession, const FIoHash& InQueryIdentity);

	FCompileContext(const FCompileContext&) = delete;
	FCompileContext& operator=(const FCompileContext&) = delete;

	virtual ICompileFileSystem& GetFileSystem() override;

	virtual ICompileSession& GetSession() override;

	virtual void NotifyHandleOpened(const FIoHash& Identity, const FDataItemType* ReaderType) override;

	virtual void FinalizeHandle(const FIoHash& Identity, void* Object, const FDataItemType* Type) override;
	virtual void FinalizeHandleBytes(const FIoHash& Identity, TArray64<uint8>&& Bytes) override;
	virtual void FinalizeHandleEmpty(const FIoHash& Identity) override;
	virtual void FinalizeHandleForward(const FIoHash& Identity, const FIoHash& Target) override;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) override;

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
	virtual FIoHash CreateHandleIdentity() override;

private:
	// Asserts that the handle is one the query produces
	void CheckProducesHandle(const FIoHash& Identity) const;

	ICompileSession& Session;

	// Identity of the query that runs in the context
	const FIoHash QueryIdentity;
};
