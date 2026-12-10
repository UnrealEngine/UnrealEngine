// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * What compose read of one level (ComposeEntityRecordLevel's report), for the EntityMetaData module (the levels report, the metadata viewer, its
 * tests): not part of the module's public API.
 */

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "UObject/NameTypes.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/TopLevelAssetPath.h"

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Compose
{

/** One value a level sets itself in a component's payload, as CollectPropertyPathsSetAtLevel lists it. */
struct FPropertyPathSetAtLevel
{
	/**
	 * "Field" or "<subobject property path>.Field": payload field names, as the payload struct names them (the form of
	 * FEntityMetaDataComposedComponent::StaleFields and FReadResult::StaleFields).
	 */
	FEntityMetaDataRecordPath Path;

	/**
	 * How the level sets the value:
	 *   - Replace: the value set whole here (a value, a struct set whole, a container replaced);
	 *   - Add: a subobject that starts from its class's defaults at this level (everything in it is this level's), or an element it added;
	 *   - Modified: a container this level changed element by element.
	 */
	EOverriddenPropertyOperation Operation = EOverriddenPropertyOperation::Replace;
};

/**
 * What ComposeEntityRecordLevel read of the level it composed (InLevelRecord).
 *
 * Results:
 *   - the decoded operations;
 *   - what was decided for each component the level adds or modifies.
 *
 * Why: compose drops this (the composed record keeps values, not operations). Callers that show what each level wrote (the metadata viewer)
 * ask for it.
 */
struct FComposeLevelReport
{
	/** What ComposeEntityRecordLevel decided for one component its level adds or modifies. */
	struct FComponent
	{
		/** The name the level's package saved the component under: the operation's key, even when compose moved the component to another name. */
		FName SavedName;

		/**
		 * Add or Modified, as the level's components delta says. Remove only in the metadata viewer's levels report
		 * (Read::FEntityLevelsReport::FLevel::Components), which lists the components a level removes with this type too.
		 */
		EOverriddenPropertyOperation Operation = EOverriddenPropertyOperation::None;

		/** The class the component has at this level, after redirects; empty when it could not be found. */
		FTopLevelAssetPath ClassPath;

		/**
		 * The level put a component of another class in place of the inherited one of this name (RecordLoadingRules::DecideComponentClassConflict:
		 * replaced in place, renamed out of the way, or read over a subclass).
		 */
		bool bClassReplaced = false;

		/** The class of the inherited component of this name, when bClassReplaced. */
		FTopLevelAssetPath InheritedClassPath;

		/** Saved without values (BuildEntityRecord lists it without them): the level names the component and inherits all of its values. */
		bool bSavedWithoutValues = false;

		/** Compose could not resolve the component at this level (its class not in memory, its bytes unreadable): unresolved at this level. */
		bool bUnreadable = false;

		/** Compose leaves the component out, as loading drops it (a class an instance-only redirect removes, a class that no longer exists). */
		bool bLeftOut = false;

		/** The whole payload set at this level (IsPayloadSetWhole): every value of the component is this level's. */
		bool bWholeComponent = false;

		/** The values the level sets itself (CollectPropertyPathsSetAtLevel), when the component's values were read. */
		TArray<FPropertyPathSetAtLevel> SetPaths;

		/** The subobject property paths that start from their class's defaults at this level (FComponentLevel::NewSubObjects). */
		TArray<FEntityMetaDataRecordPath> NewSubObjects;
	};

	/** Every operation the level's components delta holds (DecodeComponentsDelta), by saved name. */
	TMap<FName, EOverriddenPropertyOperation> Operations;

	/** The components the level adds or modifies, by the name compose gives them (the key of FEntityMetaDataComposedRecord::Components). */
	TMap<FName, FComponent> Components;

	/** The level's components delta could be read (with its package's classes). */
	bool bDeltaRead = false;
};

} // namespace UE::EntityMetaData::Compose

#endif // WITH_EDITORONLY_DATA
