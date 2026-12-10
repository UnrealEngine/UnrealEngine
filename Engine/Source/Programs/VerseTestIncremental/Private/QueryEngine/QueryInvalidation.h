// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "Templates/UniquePtr.h"

struct FDataItemType;
struct FExecutionRecord;
struct FHandleEntry;
class FQueryRegistration;

/**
 * The stale check, run at the start of a build. Runs no query.
 * Every completed query in ChangedExternalQueries becomes stale and loses its result.
 * So does every query whose result was stamped with a ReuseResult that its entry in Registrations, which is keyed
 * by base identity, does not have, or that has no entry.
 * So does every completed query that opened a handle as a type whose schema hash is not the one it recorded, or
 * that is not in SchemaTypes, which is keyed by Ness type name.
 * So does every completed query that produced a typed value saved with a schema hash its type no longer has.
 * Every completed query that opened a handle of a stale or suspect query becomes suspect, and keeps its result.
 * The handles of both are set back to pending with no content hash.
 */
void InvalidateQueries(TMap<FIoHash, TUniquePtr<FExecutionRecord>>& ExecutionRecords, TMap<FIoHash, FHandleEntry>& Handles, const TMap<FString, const FDataItemType*>& SchemaTypes, const TMap<FIoHash, TUniquePtr<FQueryRegistration>>& Registrations, const TSet<FIoHash>& ChangedExternalQueries);
