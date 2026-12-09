// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

class FJsonValue;
class FMapProperty;
class UObject;

namespace UE::ToolsetRegistry::Internal
{

namespace PropertyPath
{
	struct FResolved;
}

/**
 * Adds the elements of ValuesJson to the array, set or map Resolved names on Object. An array takes a JSON array from Index on, or at
 * the end for INDEX_NONE. A set takes a JSON array and a map a JSON object of entries, both with INDEX_NONE only.
 * Returns the index each element was added at, -1 for a value the set already held, or an error as a fragment to compose as
 * "'<Path>' <error>". Nothing was added on an error, unless it reports a change its owner made when notified of the elements.
 */
TValueOrError<TArray<int32>, FString> AddElementsFromJson(UObject* Object, const PropertyPath::FResolved& Resolved, const TSharedPtr<FJsonValue>& ValuesJson, int32 Index);

/**
 * Removes elements of the array, set or map Resolved names on Object. ElementsJson, a JSON array, lists indices for an array,
 * values for a set and keys for a map. The error is the same kind of fragment.
 */
TValueOrError<void, FString> RemoveElementsFromJson(UObject* Object, const PropertyPath::FResolved& Resolved, const TSharedPtr<FJsonValue>& ElementsJson);

/** That the map holds no entry with any of JsonKeys, at least one, with the keys it holds, as the same kind of fragment. */
FString DescribeMissingMapKeys(const FMapProperty* MapProperty, const void* MapMemory, TConstArrayView<FString> JsonKeys);

}  // namespace UE::ToolsetRegistry::Internal
