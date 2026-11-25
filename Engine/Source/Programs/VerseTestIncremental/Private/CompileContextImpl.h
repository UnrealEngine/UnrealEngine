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

	virtual void NotifyHandleFilled(uint64 HandleId) override;

	virtual void Suspend(const TCompileHandleUntyped& WaitingOnHandle) override;

	// Handles filled since the fiber was last resumed
	TArray<uint64> FilledHandleIds;

	// Handle the query suspended on, 0 if none
	uint64 WaitingOnHandleId = 0;

private:
	ICompileSession& Session;
};
