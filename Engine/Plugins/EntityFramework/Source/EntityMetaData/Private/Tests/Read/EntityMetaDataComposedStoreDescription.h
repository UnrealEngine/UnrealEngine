// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Test support comparing two composes of a store: everything composing decided, as lines read through a resolved entity tree of the store.
 */

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

class UEntityClassMetaData;

namespace UE::EntityMetaData
{
class FEntityMetaDataStore;
}

namespace UE::EntityMetaData::Tests
{

/**
 * Everything composing decided for a store, one line per entity, for comparing two composes of the store (an incremental compose against a full
 * one): for every record its issues and composed record, and for every resolved entity (template-only ones included) its issues and what
 * the readers give (world transform, mesh, visualization, component classes, children).
 */
void DescribeComposedStore(const FEntityMetaDataStore& InStore, UEntityClassMetaData* InClassMetaData, TMap<FString, FString>& OutLines);

/** The lines of two DescribeComposedStore that differ, or are only in one of them, as readable strings. */
void DiffComposedStoreDescriptions(const TMap<FString, FString>& InA, const TMap<FString, FString>& InB, TArray<FString>& OutDiffs);

} // namespace UE::EntityMetaData::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
