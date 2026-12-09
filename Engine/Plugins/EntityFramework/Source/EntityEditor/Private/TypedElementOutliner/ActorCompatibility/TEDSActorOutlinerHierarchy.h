// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorHierarchy.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::Outliner
{
	class FTedsOutlinerImpl;
}
class FTEDSActorOutlinerMode;

/* A hybrid hierarchy that keeps compatibility with existing FActorHierarchy features, but constructs items that have data in
 * TEDS through it.
 * Inherits from ISceneOutlinerHierarchy, which is responsible for creating the items you want to populate the Outliner
 * with and establishing hierarchical relationships between the items
 */
class FTEDSActorOutlinerHierarchy : public FActorHierarchy
{
public:
	FTEDSActorOutlinerHierarchy(FTEDSActorOutlinerMode* InMode, const TWeakObjectPtr<UWorld>& World,
		const TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl>& InTedsOutlinerImpl);
	
	virtual ~FTEDSActorOutlinerHierarchy() override;
			
	/** Create a linearization of all applicable items in the hierarchy */
	virtual void CreateItems(TArray<FSceneOutlinerTreeItemPtr>& OutItems) const override;
	/** Create a linearization of all direct and indirect children of a given item in the hierarchy */
	virtual void CreateChildren(const FSceneOutlinerTreeItemPtr& Item, TArray<FSceneOutlinerTreeItemPtr>& OutChildren) const override;
	/** Find or optionally create a parent item for a given tree item */
	virtual FSceneOutlinerTreeItemPtr FindOrCreateParentItem(const ISceneOutlinerTreeItem& Item, const TMap<FSceneOutlinerTreeItemID, FSceneOutlinerTreeItemPtr>& Items, bool bCreate = false) override;

protected:

	void CreateTEDSItems(UWorld* InWorld, TArray<FSceneOutlinerTreeItemPtr>& OutItems) const;
	void CreateActorItems(UWorld* InWorld, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows, TArray<TNotNull<AActor*>> Actors,
		TArray<FSceneOutlinerTreeItemPtr>& OutItems, TArray<UWorld*> ActorWorlds) const;

	void RegisterQueries();
	void UnregisterQueries();

	// TEDS observer callbacks
	void OnActorAddedToTEDS(UE::Editor::DataStorage::RowHandle ActorRowHandle, AActor* Actor, const UWorld* World);
	void OnActorRemovedFromTEDS(const AActor* Actor, const UWorld* World);
	void OnActorMoved(const AActor* InActor, const UWorld* World) const;
	
	// FActorHierarchy
	virtual void OnLevelActorAdded(AActor* InActor) override;
	virtual void OnLevelActorDeleted(AActor* InActor) override;
	virtual void OnLevelActorAttached(AActor* InActor, const AActor* InParent) override;
	virtual void OnLevelActorDetached(AActor* InActor, const AActor* InParent) override;
	virtual void OnLoadedActorAdded(AActor& InActor) override;
	virtual void OnLoadedActorRemoved(AActor& InActor) override;
	virtual void OnLevelAdded(ULevel* InLevel, UWorld* InWorld) override;
	virtual void OnLevelRemoved(ULevel* InLevel, UWorld* InWorld) override;
	
	virtual FSceneOutlinerTreeItemPtr CreateItemForActor(AActor* InActor, bool bForce = false) const override;
	virtual FSceneOutlinerTreeItemPtr CreateItemForFolder(const FFolder& InFolder, const TWeakObjectPtr<UWorld>& InWorld, bool bForce = false) const override;

protected:

	FTEDSActorOutlinerMode* TEDSOutlinerMode;
	
	UE::Editor::DataStorage::QueryHandle ActorRowHandlesQuery;
	UE::Editor::DataStorage::QueryHandle EntityRowHandlesQuery;

	// Friend the temporary class for now, since we cannot manage the lifetime of FObserver queries
	friend class FTEDSOutlinerHierarchyManager;

	// Queries to track addition/removal of actors and entities
	// TODO: Eventually this should live in FBaseTEDSOutlinerMode and be done in a generic fashion
	TArray<UE::Editor::DataStorage::QueryHandle> ObserverQueries;

	// The actual model for the TEDS Outliner
	TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl> TedsOutlinerImpl;

	// Delegate for function by TEDSOutlinerImpl when the hierarchy changes
	FDelegateHandle HierarchyChangedHandle;

	// Hierarchy interface used to query information for entities
	UE::Editor::DataStorage::FHierarchyHandle EntityHierarchyHandle;
};

