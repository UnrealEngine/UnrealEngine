// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"

#include "Containers/Array.h"

class FCompileContext final : public ICompileContext
{
public:
	explicit FCompileContext(ICompileSession& InSession);

	FCompileContext(const FCompileContext&) = delete;
	FCompileContext& operator=(const FCompileContext&) = delete;

	virtual ICompileFileSystem& GetFileSystem() override;

	virtual ICompileSession& GetSession() override;

	virtual void NotifyHandleAllocated(const FIoHash& Identity) override;

	virtual void NotifyHandleOpened(const FIoHash& Identity) override;

	virtual void FinalizeHandle(const FIoHash& Identity) override;

	virtual void FinalizeEmptyHandle(const FIoHash& Identity) override;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) override;

	// Finalizes what the query allocated and did not finalize itself
	void FinalizeAllocatedHandles();

	// Allocated by this query, not yet finalized
	TArray<FIoHash> AllocatedIdentities;

	// Handles the query read, each once, in the order it first read them
	TArray<FOpenedHandle> OpenedHandles;

	// Handles finalized since the fiber was last resumed
	TArray<FIoHash> FilledIdentities;

	// Handle the query suspended on, zero if none
	FIoHash WaitingOnIdentity;

private:
	ICompileSession& Session;
};
