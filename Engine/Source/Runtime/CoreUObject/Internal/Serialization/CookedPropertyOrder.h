// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class FProperty;
class UStruct;

/**
 * Temporary: unversioned (cooked) property data keeps the old property order of types whose properties moved to a
 * partial or to another class, so the move does not change every cooked package that sets those properties (and does
 * not grow the patch).
 *
 * The unversioned schema of a struct is its PropertyLink order, which changes when a property moves to a partial (they
 * go after the class's own properties) or to a base class. List each moved property in the engine ini:
 *   [CookedPropertyOrder]
 *   +Move=(Struct=/Script/RenderAssets.StreamableRenderAsset,Property=NoRefStreamingLODBias,Before=StreamingIndex)
 * Struct is the type whose old order to keep (the type the property used to be in), with its path as it is now. Property
 * and Before are current names: the moved property and the property it came before in the old order, or None if it was
 * last (or is new and must not shift the properties after it). The move applies to the schema of Struct and of every
 * struct derived from it. Moves apply in ini order. Before must not be editor-only (builds without editor-only data do
 * not have it); name the next property that is not.
 *
 * The list is read once from the GEngineIni of the process, the same for every target platform, so put it in Base or
 * Default Engine ini, not in a platform ini. Changing the list invalidates every package of an incremental cook.
 *
 * Cost: one call when a struct's unversioned schema is created (once per struct per process), which without moves
 * returns at once and with moves does one set lookup per super, without locks; serialization itself pays nothing
 * extra.
 *
 * To cook the real order, remove the ini list (one patch for all the moved properties). Remove this file and its
 * callers when no list is left.
 */
namespace UE::CookedPropertyOrder
{
	/**
	 * Struct's unversioned schema properties in cooked order. False, and OutProperties untouched, if no move applies.
	 * Called once per struct; the caller caches the result with the struct's schema.
	 */
	COREUOBJECT_API bool GetPropertyOrder(const UStruct* Struct, bool bSkipEditorOnly, TArray<FProperty*>& OutProperties);

#if WITH_EDITOR
	/** The moves as one string, empty without moves; the cooker stores it with its settings so that changing it invalidates the cook. */
	COREUOBJECT_API FString GetMovesString();

	/** Reads the ini list again on next use. Schemas created before keep their order. */
	COREUOBJECT_API void ResetForTest();
#endif
}
