// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "IO/IoHash.h"
#include "Templates/UniquePtr.h"

struct FExecutionRecord;
struct FHandleEntry;

/**
 * The stale check, run at the start of a build. Runs no query.
 * Every completed query registered as EQueryValidation::External becomes stale and loses its result.
 * Every completed query that opened a handle of a stale or suspect query becomes suspect, and keeps its result.
 * The handles of both are set back to pending with no content hash.
 */
void InvalidateQueries(TMap<FIoHash, TUniquePtr<FExecutionRecord>>& ExecutionRecords, TMap<FIoHash, FHandleEntry>& Handles);
