// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"

/** The outcome of an edit through the array, set and map accessors below. Callers format their own message. */
enum class EPropertyContainerAccessResult : uint8
{
	Success,
	/** An index names no element, or is past the end for an add. */
	IndexOutOfRange,
	FixedSize,
	DuplicateElement,
	ElementNotFound,
	/** The container was gone before its turn came for an element. The elements before that one were edited. */
	ContainerLost,
	/** An owner changed the container size when notified before or after an element edit. The edits still to make were not made. */
	ContainerChangedDuringIteration,
};

/** Builds the change notification of one container edit from its change type and element index. */
using FPropertyContainerBuildChangeNotifyFunc = TFunction<TUniquePtr<FPropertyAccessChangeNotify>(EPropertyChangeType::Type ChangeType, int32 ElementIndex)>;

/** The address the container has now, or null once nothing holds it any more. */
using FPropertyContainerResolveFunc = TFunction<void*()>;

/**
 * Adds and removes elements of one array. Each edit sends the change notification the details panel sends for it, with the index
 * of the element, and is refused where EditFixedSize forbids it there. A refused edit changes nothing.
 * It asks for the address of the array before each element, since an owner can move the array when notified of the element before.
 * A value given to it points to a value of the element type, and is copied before the first edit.
 */
class FPropertyArrayAccessor
{
public:
	FPropertyArrayAccessor(const FArrayProperty* InArrayProperty, FPropertyContainerResolveFunc InResolveFunc, FPropertyContainerBuildChangeNotifyFunc InBuildChangeNotifyFunc);

	int32 Num() const;

	/**
	 * Adds a copy of each value, in order, from Index on, or at the end for INDEX_NONE. Every value is checked before the first is added.
	 * Each element is one ArrayAdd carrying its value.
	 */
	EPropertyContainerAccessResult Add(TConstArrayView<const void*> Values, int32 Index, TArray<int32>& OutAddedIndices);

	/** Removes the elements at Indices, as they are before the call, one ArrayRemove each from the highest index down. */
	EPropertyContainerAccessResult Remove(TConstArrayView<int32> Indices);

private:
	const FArrayProperty* ArrayProperty;
	FPropertyContainerResolveFunc ResolveFunc;
	FPropertyContainerBuildChangeNotifyFunc BuildChangeNotifyFunc;
};

/**
 * Adds and removes elements of one set, under the same contract as FPropertyArrayAccessor. An element is named by its value,
 * and the index of a notification is its position in the iteration order of the set.
 */
class FPropertySetAccessor
{
public:
	FPropertySetAccessor(const FSetProperty* InSetProperty, FPropertyContainerResolveFunc InResolveFunc, FPropertyContainerBuildChangeNotifyFunc InBuildChangeNotifyFunc);

	int32 Num() const;

	/** The position in the iteration order of the element equal to Value, or INDEX_NONE when the set holds none. */
	int32 Find(const void* Value) const;

	/**
	 * Adds a copy of each value the set does not hold yet, as one ArrayAdd each. Every value is checked before the first is added.
	 * OutAddedIndices receives the index each value was added at, or INDEX_NONE for a value the set already held.
	 */
	EPropertyContainerAccessResult Add(TConstArrayView<const void*> Values, TArray<int32>& OutAddedIndices);

	/** Removes the element equal to each value, as one ArrayRemove each. Every value is found before the first element is removed. */
	EPropertyContainerAccessResult Remove(TConstArrayView<const void*> Values);

private:
	const FSetProperty* SetProperty;
	FPropertyContainerResolveFunc ResolveFunc;
	FPropertyContainerBuildChangeNotifyFunc BuildChangeNotifyFunc;
};

/**
 * Adds and removes entries of one map, under the same contract as FPropertyArrayAccessor. An entry is named by its key,
 * and the index of a notification is its position in the iteration order of the map.
 */
class FPropertyMapAccessor
{
public:
	FPropertyMapAccessor(const FMapProperty* InMapProperty, FPropertyContainerResolveFunc InResolveFunc, FPropertyContainerBuildChangeNotifyFunc InBuildChangeNotifyFunc);

	int32 Num() const;

	/** The position in the iteration order of the entry whose key equals Key, or INDEX_NONE when the map holds none. */
	int32 Find(const void* Key) const;

	/** Adds a copy of each key with the value at the same index, as one ArrayAdd each. Refused whole when the map holds one of the keys. */
	EPropertyContainerAccessResult Add(TConstArrayView<const void*> Keys, TConstArrayView<const void*> Values, TArray<int32>& OutAddedIndices);

	/** Removes the entry of each key, as one ArrayRemove each. Every key is found before the first entry is removed. */
	EPropertyContainerAccessResult Remove(TConstArrayView<const void*> Keys);

private:
	const FMapProperty* MapProperty;
	FPropertyContainerResolveFunc ResolveFunc;
	FPropertyContainerBuildChangeNotifyFunc BuildChangeNotifyFunc;
};
