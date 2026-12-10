// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "TypedElementCompatibilityColumns.generated.h"

class UObject;
class UWorld;

/**
 * Column containing a non-owning reference to a UObject.
 */
USTRUCT(meta = (DisplayName = "UObject reference"))
struct FTypedElementUObjectColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// If the UObject is accessed during an OnRemove event that is triggered by the garbage collection, the UObject will
	// already be marked as unreachable and regular functions to retrieve the UObject will return an nullptr. In these cases
	// use the unreachable versions such as Get(/*bEvenIfPendingKill*/ true) or GetEvenIfUnreachable().
	TWeakObjectPtr<UObject> Object;
};

/**
 * Column containing information to uniquely identify the UObject, e.g. for use by the garbage collection.
 */
USTRUCT(meta = (DisplayName = "UObject ID"))
struct FTypedElementUObjectIdColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	uint32 Id;
	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	int32 SerialNumber;
};

/**
 * Column containing a non-owning reference to an arbitrary object. It's strongly recommended
 * to also add a FTypedElementScriptStructTypeInfoColumn to make sure the type can be safely
 * recovered.
 */
USTRUCT(meta = (DisplayName = "External object reference"))
struct FTypedElementExternalObjectColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	void* Object;
};

/**
 * Tag to identify a row with a Class Default Object (CDO).
 * If there's a FTypedElementUObjectColumn, the stored object will be a CDO if this tag is present.
 */
USTRUCT(meta = (DisplayName = "Class Default Object"))
struct FTypedElementClassDefaultObjectTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Actor", Deprecated = "6.0", DeprecationMessage = "Use GetTableInfo(StandardActorTableName) and retrieve the id tag instead."))
struct UE_DEPRECATED(6.0, "Use GetTableInfo(StandardActorTableName) and retrieve the id tag instead.") FTypedElementActorTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Column that stores a reference to the world.
 */
USTRUCT(meta = (DisplayName = "World"))
struct FTypedElementWorldColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<UWorld> World;
};

/**
* Tag to identify a row with a UWorld. If there's a FTypedElementUObjectColumn, the stored object will be
 * a UWorld if this tag is present.
 */
USTRUCT(meta = (DisplayName = "World Tag"))
struct FEditorDataStorageWorldTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Column that stores a reference to a level.
 */
USTRUCT(meta = (DisplayName = "Level"))
struct FTypedElementLevelColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakObjectPtr<ULevel> Level;
};

/**
* Tag to identify a row with a ULevel. If there's a FTypedElementUObjectColumn, the stored object will be
 * a ULevel if this tag is present.
 */
USTRUCT(meta = (DisplayName = "Level Tag"))
struct FEditorDataStorageLevelTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Tag to signal that a row represents a property bag "placeholder-typed" object reference.
 * This object's class represents an unknown type and this object will generally be associated with a
 * "property bag" containing any serialized data that was loaded for it as a set of "loose" properties.
 */
USTRUCT(meta = (DisplayName = "Property bag placeholder"))
struct FTypedElementPropertyBagPlaceholderTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Tag to signal that a row contains an object with at least one loose property associated with it.
 */
USTRUCT(meta = (DisplayName = "Loose property"))
struct FTypedElementLoosePropertyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Column containing the ID Name of the UObject.
 */
USTRUCT(meta = (DisplayName = "Name"))
struct FEditorDataStorageUObjectIdNameColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable, Sortable))
	FName IdName;
};

/**
 * Tag on a row that to denote this is a PIE specific row (e.g PIE actors, PIE folders)
 */
USTRUCT(meta = (DisplayName = "PIE Object"))
struct FEditorDataStoragePieObjectTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Tag on a row that stores the editor only guid of the row
 */
USTRUCT(meta = (DisplayName = "Guid"))
struct FEditorDataStorageGuidColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	FGuid Guid;
};

namespace UE::Editor::DataStorage
{
	using FUObjectIdNameColumn = FEditorDataStorageUObjectIdNameColumn;
	using FLevelColumn = FTypedElementLevelColumn;
	using FLevelTag = FEditorDataStorageLevelTag;
	using FWorldTag = FEditorDataStorageWorldTag;
	using FPieObjectTag = FEditorDataStoragePieObjectTag;
	using FGuidColumn = FEditorDataStorageGuidColumn;
}  // namespace UE::Editor::DataStorage