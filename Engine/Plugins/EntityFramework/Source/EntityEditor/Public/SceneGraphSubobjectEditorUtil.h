// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h" // FEditorDataStorageColumn
#include "DataStorage/Handles.h"
#include "SubobjectDataAdapterBase.h" // FSubobjectDataSubsystemContextData_TedsRow
#include "UObject/ObjectMacros.h"

#include "SceneGraphSubobjectEditorUtil.generated.h"

struct FSubobjectData;
struct FSubobjectDataSubsystemContextData_TedsRow;
class UClass;

USTRUCT()
struct FSceneGraphSubobjectRepresentedClass final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	TWeakObjectPtr<UClass> RepresentedClass;

	// A readable superclass the row is shown as instead of RepresentedClass. Unset when it's shown as RepresentedClass.
	TWeakObjectPtr<const UClass> DisplayedClass;
};

USTRUCT()
struct FSceneGraphSubobjectNumRepresentedClassInstances final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	int32 NumInstances;
};

// Tag provided to a row for a SubobjectData indicating that this represents entities
USTRUCT()
struct FSceneGraphSubobjectEntity final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

// Tag provided to a row for SubobjectData indicating it represents components
USTRUCT()
struct FSceneGraphSubobjectComponent final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::SceneGraphEditorUtil
{
	/**
	 * Returns true if the given context data represents an entity or entity component.
	 */
	ENTITYEDITOR_API bool RepresentsSceneGraphItem(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Returns true if given context data represents an entity
	 */
	ENTITYEDITOR_API bool RepresentsSceneGraphEntity(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Returns true if given context data represents a scene graph component
	 */
	ENTITYEDITOR_API bool RepresentsSceneGraphComponent(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Gets TEDS row handles for the items represented by the given context data
	 */
	ENTITYEDITOR_API TArray<UE::Editor::DataStorage::RowHandle, TInlineAllocator<1>> GetRepresentedItems(
		const UE::Editor::DataStorage::ICoreProvider& CoreProvider,
		const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Gets the class represented by the context data. The represented items are expected to all have the same class.
	 */
	ENTITYEDITOR_API UClass* GetRepresentedClass(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Gets the class the context data is shown as, which can be a readable superclass of the represented class. Use it for names and tooltips,
	 * and GetRepresentedClass for anything that acts on the class.
	 */
	ENTITYEDITOR_API const UClass* GetDisplayedClass(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Gets the number of items of the represented class. The items are expected to all have the same class.
	 */
	ENTITYEDITOR_API int32 GetRepresentedClassInstances(const UE::Editor::DataStorage::ICoreProvider& CoreProvider, const FSubobjectDataSubsystemContextData_TedsRow& ContextData);

	/**
	 * Returns true if the given subobject data row represents a component that has been removed from a prefab instance
	 */
	bool IsRemovedComponentRow(const FSubobjectData& SubobjectData);
}
