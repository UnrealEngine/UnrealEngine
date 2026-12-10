// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "RHIFwd.h"
#include "Templates/Function.h"

class FRHIPoolResource;
struct FRHIPoolAllocationData;

/**
@brief Accumulates pool defragmentation copies during Defrag(), flushed once per frame by the
	   backend.
**/
class FRHIPoolDefragCopyQueue
{
public:

	struct FCopyOp
	{
		// Owner of both blocks, and the key Cancel matches on.
		FRHIPoolResource* Resource = nullptr;

		// Copy source.
		FRHIPoolAllocationData* OldBlock = nullptr;

		// Copy destination.
		FRHIPoolAllocationData* NewBlock = nullptr;
	};

	// Queue a copy for the next Flush. Ops are encoded in the order they were enqueued.
	RHICORE_API void Enqueue(const FCopyOp& InOp);

	// Drop every pending op belonging to this resource
	RHICORE_API void Cancel(FRHIPoolResource* InResource);

	// Write every pending op, fence once
	RHICORE_API void Flush(
		FRHIContextArray const& Contexts,
		TFunctionRef<void(FRHIContextArray const&, const FCopyOp&)> EncodeCopy,
		TFunctionRef<void(FRHIContextArray const&)> FenceAllPipes);

	/** Number of ops awaiting the next Flush. */
	RHICORE_API int32 NumPending() const;

private:

	mutable FCriticalSection CS;

	TArray<FCopyOp> PendingOps;
};
