// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "PrefabRemovedItemsFactory.generated.h"

// Factory that tracks things explicitly removed on a prefab instance so the UI can surface them as ghost rows.
// Covers both removed components (shown in the outliner/subobject editor) and removed child entities (shown in the outliner)
UCLASS()
class UPrefabRemovedItemsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

private:
	/** Delta observers that add/remove ghost rows when a component is deleted from or restored on a prefab instance. */
	void SetupQueries_RemovedComponentObservers(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Delta observers that add/remove ghost rows when an entity is deleted from or restored on a prefab instance. */
	void SetupQueries_RemovedEntityObservers(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Lifecycle queries: reconciles ghosts on prefab init and cleans up orphans when a parent dies. */
	void SetupQueries_PrefabInitReconcile(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Propagates the FTypedElementSyncFromWorldTag to all removed-item ghost children when the parent prefab syncs. */
	void SetupQueries_PropagateSyncFromWorldTag(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Mirrors the parent prefab instance's visibility state onto its ghost row children when the parent's visibility changes. */
	void SetupQueries_PropagateVisibilityToGhostRows(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Mirrors the parent prefab instance's world column onto its ghost row children, or removes it when the parent has none. */
	void SetupQueries_SyncGhostWorldColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Acquires and attaches a row-keyed TEv1 handle when a removed-item ghost row is created, 
	 *  so the display row can be driven through the TypedElement interfaces. */
	void SetupQueries_AcquireRowElementHandles(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Destroys the row-keyed TEv1 handle when a display row carrying one is removed, so the owner store doesn't leak. */
	void SetupQueries_CleanupRowElementHandles(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	/** Table storing one row per explicitly-removed component on a prefab instance. */
	UE::Editor::DataStorage::TableHandle PrefabRemovedComponentsTable;

	/** Table storing one ghost row per entity removed from a prefab instance's archetype. */
	UE::Editor::DataStorage::TableHandle PrefabRemovedEntitiesTable;

	/** Read-only subquery used to walk up the editor object hierarchy one row at a time, checking for FPrefabColumn at each step. */
	UE::Editor::DataStorage::QueryHandle HierarchyWalkSubquery = UE::Editor::DataStorage::InvalidQueryHandle;

	/** Read-only subquery on FTypedElementWorldColumn. Used by the ghost world sync to read the parent prefab instance's world. */
	UE::Editor::DataStorage::QueryHandle WorldColumnReadOnlyQuery = UE::Editor::DataStorage::InvalidQueryHandle;
};
