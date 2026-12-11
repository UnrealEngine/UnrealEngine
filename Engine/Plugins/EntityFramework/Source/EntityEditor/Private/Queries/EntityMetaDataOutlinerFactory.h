// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"

#include "EntityMetaDataOutlinerFactory.generated.h"

class UWorld;
struct FEndLoadPackageContext;

namespace UE::EntityMetaData::Read
{
	class FResolvedEntityTree;
}

namespace UE::EntityEditor::MetaDataOutliner
{
	class FEntityMetaDataOutlinerMirror;
}

/**
 * Shows the entities of the editor worlds that are not loaded in the outliner: one mirror (FEntityMetaDataOutlinerMirror) per editor world
 * that has a resolved entity tree (UEntityWorldMetaData::GetResolvedTree), which keeps one row per tree node (FEntityMetaDataTag).
 *
 * Results:
 *   - a mirror starts with its world's tree (OnResolvedTreeCreated), or late for the worlds that already have one, and goes with it
 *     (OnResolvedTreeRemoving);
 *   - the mirrors apply their queued tree changes once per TEDS update, after it completed;
 *   - a loaded entity row hides its metadata row: an observer of FEntityTag pushes a command that tells the mirror of the entity's world,
 *     which links the two in its next pass;
 *   - a loaded entity row that goes away gives the metadata row back: a second observer of FEntityTag tells the mirrors, which show the row
 *     again in their next pass, unless the entity was deleted;
 *   - a loaded entity row that gets or loses FHideRowFromUITag (an editor mode that hides the entity, for one) is told to the mirrors by
 *     two observers of that tag; the mirrors hide, or show again, the rows of the entities under it that are not loaded;
 *   - a package that finished loading is told to the mirrors, which read again the class of the rows that were filled before their class
 *     was in memory: this is when the row of a prefab instance gets its prefab column.
 *
 * Off when SceneGraph.EntityMetaData.Outliner.Enabled is false, or when no world has a tree (SceneGraph.EntityMetaData.Enabled).
 */
UCLASS()
class UEntityMetaDataOutlinerFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	virtual void PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

	/** The name of the table of the metadata rows. */
	static const FName TableName;

private:
	void HandleTreeCreated(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree);
	void HandleTreeRemoving(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree);
	void HandleUpdateCompleted();

	/** Packages finished loading (FCoreUObjectDelegates::OnEndLoadPackage): told to every mirror. */
	void HandleEndLoadPackage(const FEndLoadPackageContext& InContext);

	/** A loaded entity row was added: told to the mirror of its object's world. Runs as a command pushed by the FEntityTag observer. */
	void HandleEntityRowAdded(UE::Editor::DataStorage::RowHandle InEntityRow, const UObject* InEntity);

	/** A loaded entity row is going away: told to every mirror, as the row's object may be gone already. Runs in the FEntityTag observer. */
	void HandleEntityRowRemoved(UE::Editor::DataStorage::RowHandle InEntityRow);

	/** A loaded entity row got or lost FHideRowFromUITag: told to every mirror. Runs in the observers of that tag. */
	void HandleEntityRowHiddenChanged(UE::Editor::DataStorage::RowHandle InEntityRow);

	void StartMirror(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree);

	/** Starts a mirror for every editor world that has a tree and no mirror yet. */
	void StartMirrorsForExistingWorlds();

	/** Detaches every mirror, removing its rows when bRemoveRows. */
	void StopAllMirrors(bool bRemoveRows);

	/** Gives the mirror every loaded entity row of its world. */
	void SeedLoadedEntityRows(UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror& InMirror);

	TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror> FindMirror(const UWorld* InWorld) const;

	TArray<TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>> Mirrors;

	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	UE::Editor::DataStorage::TableHandle MetaDataTable = UE::Editor::DataStorage::InvalidTableHandle;
	UE::Editor::DataStorage::QueryHandle AllEntitiesQuery = UE::Editor::DataStorage::InvalidQueryHandle;

	FDelegateHandle TreeCreatedHandle;
	FDelegateHandle TreeRemovingHandle;
	FDelegateHandle UpdateCompletedHandle;
	FDelegateHandle EndLoadPackageHandle;

	/** SceneGraph.EntityMetaData.Outliner.Enabled at the last update. */
	bool bWasEnabled = false;
};
