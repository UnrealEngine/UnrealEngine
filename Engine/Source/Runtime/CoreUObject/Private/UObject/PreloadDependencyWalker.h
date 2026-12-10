// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"

class UObject;
class UStruct;

namespace UE::CoreUObject::Private
{
	/** True when save.CookCacheLookups is set in the cook commandlet. Gates the FSaveContext lookup caches (read once per save) and the walk below. */
	bool IsCookLookupCacheEnabled();

	/**
	 * Appends the ICppStructOps::GetPreloadDependencies results of every struct value nested in StructValue, in
	 * TPropertyValueIterator<FStructProperty> full-recursion order. When IsCookLookupCacheEnabled(), subtrees whose
	 * static type cannot contain a struct with the hook are skipped using a per-type cache; OutDeps is the same.
	 */
	void GatherNestedStructPreloadDependencies(const UStruct* Struct, const void* StructValue, TArray<UObject*>& OutDeps);
}
