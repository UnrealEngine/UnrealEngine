// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileSession.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

class ICompileFileSystem;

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

	virtual void* AllocateDataItem(uint64 HandleId, uint64 Size, uint64 Alignment, void (*Destroy)(void*)) override;

	virtual void* GetDataItem(uint64 HandleId) override;

protected:
	virtual void EnqueueQuery(FPendingQuery&& Query) override;

private:
	bool AreInputsFilled(const FPendingQuery& Query);

	struct FDataItem
	{
		void* Memory = nullptr;
		void (*Destroy)(void*) = nullptr;
	};

	ICompileFileSystem& FileSystem;

	/** Indexed by handle id - 1. Memory is null until the slot is allocated. */
	TArray<FDataItem> DataItems;

	/** Recorded but not yet run. */
	TArray<FPendingQuery> PendingQueries;
};
