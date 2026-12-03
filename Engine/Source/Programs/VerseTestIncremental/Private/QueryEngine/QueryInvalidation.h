// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "Templates/UniquePtr.h"

struct FDataItemType;
struct FExecutionRecord;
struct FHandleEntry;

/**
 * The stale check, run at the start of a build. Runs no query.
 * Every completed query in ChangedExternalQueries becomes stale and loses its result.
 * So does every completed query that opened a handle as a type whose schema hash is not the one it recorded, or
 * that is not in SchemaTypes, which is keyed by Ness type name.
 * So does every completed query that produced a typed value saved with a schema hash its type no longer has.
 * Every completed query that opened a handle of a stale or suspect query becomes suspect, and keeps its result.
 * The handles of both are set back to pending with no content hash.
 */
void InvalidateQueries(TMap<FIoHash, TUniquePtr<FExecutionRecord>>& ExecutionRecords, TMap<FIoHash, FHandleEntry>& Handles, const TMap<FString, const FDataItemType*>& SchemaTypes, const TSet<FIoHash>& ChangedExternalQueries);
