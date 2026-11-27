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

	virtual void NotifyHandleAllocated(uint64 HandleId) override;

	virtual void FinalizeHandle(uint64 HandleId) override;

	virtual void FinalizeEmptyHandle(uint64 HandleId) override;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) override;

	// Finalizes what the query allocated and did not finalize itself
	void FinalizeAllocatedHandles();

	// Allocated by this query, not yet finalized
	TArray<uint64> AllocatedHandleIds;

	// Handles finalized since the fiber was last resumed
	TArray<uint64> FilledHandleIds;

	// Handle the query suspended on, 0 if none
	uint64 WaitingOnHandleId = 0;

private:
	ICompileSession& Session;
};
