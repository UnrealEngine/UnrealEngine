// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "Misc/EnumClassFlags.h"
#include "Serialization/ArchiveUObject.h"

class UObject;

enum class EReferencerFinderFlags : uint8
{
	None = 0,
	SkipInnerReferences = 1 << 0, // Do not add inner objects to the referencers of an outer.
	SkipWeakReferences  = 1 << 1, // Do not add weak references to the referencers.
	WithSoftReferences  = 1 << 2, // Do add objects referencing the referencees via soft object pointers (TSoftObjectPtr/TSoftClassPtr). Not compatible with SkipWeakReferences.
};

ENUM_CLASS_FLAGS(EReferencerFinderFlags);

/**
 * Helper class for finding all objects referencing any of the objects in Referencees list
 */
class FReferencerFinder
{
public:
	static COREUOBJECT_API TArray<UObject*> GetAllReferencers(const TArray<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags = EReferencerFinderFlags::None);
	static COREUOBJECT_API TArray<UObject*> GetAllReferencers(const TSet<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags = EReferencerFinderFlags::None);

	/**
	 * Returns the objects that reference each of the Referencees. Referencees that are not referenced are not in the result.
	 * Only strong references are considered and objects in Referencees are not searched for references, like GetAllReferencers
	 * with SkipWeakReferences. Only SkipInnerReferences is used from Flags.
	 */
	static COREUOBJECT_API TMap<UObject*, TArray<UObject*>> GetReferencersByReferencee(const TArray<UObject*>& Referencees, const TSet<UObject*>* ObjectsToIgnore, EReferencerFinderFlags Flags = EReferencerFinderFlags::None);

	/** Called when the initial load phase is complete and we're done registering native UObject classes */
	static COREUOBJECT_API void NotifyRegistrationComplete();

	/**
	 * Set by a higher-level module that can report whether an object is being compiled asynchronously. Such objects
	 * are excluded from the search for weak references, because their properties may be modified during the search.
	 * Must be called before any call to GetAllReferencers that might run concurrently with it.
	 */
	static COREUOBJECT_API void SetIsObjectCompilingFunction(bool (*InIsObjectCompilingFunction)(const UObject*));
};
