// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIPoolDefragCopyQueue.h"

#include "Misc/AssertionMacros.h"
#include "Misc/ScopeLock.h"

void FRHIPoolDefragCopyQueue::Enqueue(const FCopyOp& InOp)
{
	check(InOp.Resource != nullptr);
	check(InOp.OldBlock != nullptr);
	check(InOp.NewBlock != nullptr);

	FScopeLock Lock(&CS);
	PendingOps.Add(InOp);
}

void FRHIPoolDefragCopyQueue::Cancel(FRHIPoolResource* InResource)
{
	if (InResource == nullptr)
	{
		return;
	}

	FScopeLock Lock(&CS);

	// Surviving ops must keep their enqueue order.
	PendingOps.RemoveAll([InResource](const FCopyOp& Op) { return Op.Resource == InResource; });
}

void FRHIPoolDefragCopyQueue::Flush(FRHIContextArray const& Contexts,
									TFunctionRef<void(FRHIContextArray const&, const FCopyOp&)> EncodeCopy,
									TFunctionRef<void(FRHIContextArray const&)> FenceAllPipes)
{
	FScopeLock Lock(&CS);

	// Nothing moved so early out
	if (PendingOps.IsEmpty())
	{
		return;
	}

	for (const FCopyOp& Op : PendingOps)
	{
		EncodeCopy(Contexts, Op);
	}

	// One fence for the whole batch.
	FenceAllPipes(Contexts);

	PendingOps.Reset();
}

int32 FRHIPoolDefragCopyQueue::NumPending() const
{
	FScopeLock Lock(&CS);
	return PendingOps.Num();
}
