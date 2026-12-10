// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

class FProperty;

#define UE_API UNREALED_API

namespace UE::OverrideOperations
{

/**
 * Resets the properties of the object to its (archetype) defaults. Does not reset subobjects.
 * Added and removed subobjects will be removed and recreated respectively.
 * Supports transactions, but does not start a transaction scope on its own.
 * @param Object The object that should be reset.
 * @param PropertyPredicate [optional] Predicate to only reset specific properties. Resets all properties if empty.
 */
UE_API bool ResetObject(TNotNull<UObject*> Object, const TFunction<bool(TNotNull<const FProperty*>)>& PropertyPredicate = {});
/**
 * Resets the properties the whole object tree to their (archetype) defaults. This includes all subobjects.
 * Added and removed subobjects will be removed and recreated respectively.
 * Supports transactions, but does not start a transaction scope on its own.
 * @param Object The (root) object that should be reset.
 * @param ObjectPredicate [optional] Predicate to only reset specific objects. Resets all objects if empty.
 * @param PropertyPredicate [optional] Predicate to only reset specific properties. Resets all properties if empty.
 */
UE_API bool ResetObjectTree(TNotNull<UObject*> Object, const TFunction<bool(TNotNull<const UObject*>)>& ObjectPredicate = {},
	const TFunction<bool(TNotNull<const UObject*>, TNotNull<const FProperty*>)>& PropertyPredicate = {});
	
/** Parameters for the ReplaceObjectWithNewClass function. */
struct FReplaceObjectWithNewClassParams
{
	/** Objects to replace references in. Will also search their subobjects. Should be set e.g. to the package or outermost package. */
	TConstArrayView<TNotNull<UObject*>> SearchForRefReplacement = {};
	
	/** Output map for objects and their replacements. */
	TMap<TNotNull<UObject*>, TNotNull<UObject*>>* OutReplacedObjects = nullptr;
};
/**
 * Tests if the ReplaceObjectWithNewClass function may be executed for the given input.
 * @param Object The object that should be replaced.
 * @param NewClass The class that should be used to create the new object.
 * @param Params Parameters to set further options.
 * @returns Returns true if the new object may be created, otherwise false.
 */
UE_API bool CanReplaceObjectWithNewClass(TNotNull<UObject*> Object, TNotNull<UClass*> NewClass, const FReplaceObjectWithNewClassParams& Params);
/**
 * Replaces an object with a new object of a different class. All subobjects, properties and overrides are copied over to the new object.
 * The old object is renamed. Optionally replaces references (e.g. on the outer that was instancing the old object).
 * @param Object The object that should be replaced.
 * @param NewClass The class that should be used to create the new object.
 * @param Params Parameters to set further options.
 * @returns Returns the new object if successful, otherwise nullptr. (Or the input if the class is already correct.)
 */
UE_API UObject* ReplaceObjectWithNewClass(TNotNull<UObject*> Object, TNotNull<UClass*> NewClass, const FReplaceObjectWithNewClassParams& Params);
}

#undef UE_API
