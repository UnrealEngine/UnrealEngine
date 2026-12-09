// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TEDSActorOutlinerHierarchy.h"

#include "ActorTreeItem.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Entity.h"
#include "EntityProxyActor.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h"
#include "TedsActorTableNames.h"
#include "LevelEntity.h"
#include "TedsOutlinerItem.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerMode.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerItem.h"
#include "WorldTreeItem.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "SSceneOutliner.h"
#include "TEDSFolderOutlinerItem.h"
#include "TedsOutlinerHelpers.h"
#include "Compatibility/SceneOutlinerTedsBridge.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Factories/TedsEditorHierarchyFactory.h"

namespace UE::TedsActorOutlinerHierarchy::Private
{
	static bool bUseTedsOutlinerFolders = false;
	
	// Cvar to allow the TEDS-Outliner to automatically take over the level editor's 4 Outliners instead of appearing as a separate tab
	static FAutoConsoleVariableRef CVarUseTEDSOutliner(
		TEXT("TEDS.UI.UseTedsOutlinerFolders"),
		bUseTedsOutlinerFolders,
		TEXT("Populate folders in the TEDS Outliner through TEDS directly. Requires TEDS.UI.SetOutlinerPurpose=HybridOutliner.")
		,FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*CVar*/)
		{
			if (FModuleManager::Get().IsModuleLoaded("EntityEditor"))
			{
				UE::Editor::Outliner::Helpers::RefreshLevelEditorOutliners();
			}
		}));
}

FTEDSActorOutlinerHierarchy::FTEDSActorOutlinerHierarchy(FTEDSActorOutlinerMode* InMode,
	const TWeakObjectPtr<UWorld>& World, const TSharedRef<UE::Editor::Outliner::FTedsOutlinerImpl>& InTedsOutlinerImpl)
	: FActorHierarchy(InMode, World)
	, TEDSOutlinerMode(InMode)
	, TedsOutlinerImpl(InTedsOutlinerImpl)
{
	RegisterQueries();
	
	Create_Internal(this, World);

	if (UE::Editor::DataStorage::ICoreProvider* DataStorage = TedsOutlinerImpl->GetStorage())
	{
		EntityHierarchyHandle = DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
	}
	
	HierarchyChangedHandle = TedsOutlinerImpl->OnHierarchyChanged().AddLambda([this](FSceneOutlinerHierarchyChangedData EventData)
	{
		HierarchyChangedEvent.Broadcast(EventData);
	});

	TedsOutlinerImpl->RecompileQueries();
}

FTEDSActorOutlinerHierarchy::~FTEDSActorOutlinerHierarchy()
{
	UnregisterQueries();
	
	TedsOutlinerImpl->OnHierarchyChanged().Remove(HierarchyChangedHandle);
}

void FTEDSActorOutlinerHierarchy::CreateItems(TArray<FSceneOutlinerTreeItemPtr>& OutItems) const
{
	if (RepresentingWorld.IsValid())
	{
		UWorld* RepresentingWorldPtr = RepresentingWorld.Get();
		check(RepresentingWorldPtr);

		// The world is not stored in TEDS, so we add it manually currently
		if (FSceneOutlinerTreeItemPtr WorldItem = Mode->CreateItemFor<FWorldTreeItem>(RepresentingWorldPtr))
		{
			OutItems.Add(WorldItem);
		}

		CreateTEDSItems(RepresentingWorldPtr, OutItems);
		CreateFolderItems(RepresentingWorldPtr, OutItems);	
		CreateUnloadedItems(RepresentingWorldPtr, OutItems);
	}

	// TEDS-Outliner TODO: Use the world column to make sure we only create items for rows in our world
	TedsOutlinerImpl->CreateItemsFromQuery(OutItems, Mode);
}

void FTEDSActorOutlinerHierarchy::CreateChildren(const FSceneOutlinerTreeItemPtr& Item,
	TArray<FSceneOutlinerTreeItemPtr>& OutChildren) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTEDSActorOutlinerHierarchy::CreateChildren);

	using namespace UE::Editor::DataStorage;

	// This is a lambda for cleaner control of the code flow
	auto CreateChildrenForEntity = [&Item, &OutChildren, this]() -> bool
	{
		ICoreProvider* DataStorage = TedsOutlinerImpl->GetStorage();

		// If this is an item not in TEDS, we cannot create children for it
		FTEDSActorOutlinerTreeItem* ActorOutlinerTreeItem = Item->CastTo<FTEDSActorOutlinerTreeItem>();
		if(!ActorOutlinerTreeItem)
		{
			return false;
		}

		// TODO: Currently TEDS only has hierarchy info for entities, so we ignore actors here
		RowHandle ItemRowHandle = ActorOutlinerTreeItem->GetRowHandle();
		if(!DataStorage->HasColumns<FEntityTag>(ItemRowHandle))
		{
			return false;
		}

		// Array to store our child items
		TArray<RowHandle> ChildItems;

		DataStorage->WalkDepthFirst(EntityHierarchyHandle, ItemRowHandle,
			[&ChildItems](const ICoreProvider&, RowHandle, RowHandle Target)
			{
				ChildItems.Add(Target);
			});

		// Actually create the items for the child entities
		// Starting at index 1 because WalkDepthFirst also includes the root (i.e the target row itself) and we don't want to include it when gathering children
		for (int32 ChildIndex = 1; ChildIndex < ChildItems.Num(); ++ChildIndex)
		{
			if(AActor* Actor = FTEDSActorOutlinerMode::GetActorFromRowHandle(DataStorage, RepresentingWorld, ChildItems[ChildIndex]))
			{
				if (FSceneOutlinerTreeItemPtr ChildActorItem = CreateItemForActor(Actor))
				{
					OutChildren.Add(ChildActorItem);
					CreateComponentItems(Actor, OutChildren);
				}
			}
		}

		return true;
	};
	
	if(CreateChildrenForEntity())
	{
		return;
	}
	
	TedsOutlinerImpl->CreateChildren(Item, OutChildren);

	// TEDS-Outliner TODO: TEDS currently doesn't have hierarchy data for actors or data in general for folders/unloaded 
	// actors etc so we fallback to the old implementation
	FActorHierarchy::CreateChildren(Item, OutChildren);
}

FSceneOutlinerTreeItemPtr FTEDSActorOutlinerHierarchy::FindOrCreateParentItem(const ISceneOutlinerTreeItem& Item,
	const TMap<FSceneOutlinerTreeItemID, FSceneOutlinerTreeItemPtr>& Items, bool bCreate)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Outliner;

	// This is a lambda for cleaner control of the code flow
	auto FindOrCreateParentItemForEntity = [this, &Item, &Items, bCreate](FSceneOutlinerTreeItemPtr& OutFoundParent) -> bool /* Whether we handled the op (even if we didn't find a parent) */
	{
		ICoreProvider* DataStorage = TedsOutlinerImpl->GetStorage();
		const FTEDSActorOutlinerTreeItem* ActorOutlinerTreeItem = Item.CastTo<FTEDSActorOutlinerTreeItem>();

		// If this item is not a TEDS item, we are not handling it
		if(!ActorOutlinerTreeItem)
		{
			return false;
		}
		
		RowHandle ItemRowHandle = ActorOutlinerTreeItem->GetRowHandle();

		RowHandle ParentRowHandle = DataStorage->GetParentRow(EntityHierarchyHandle, ItemRowHandle);

		FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(ParentRowHandle);
		if(!ObjectColumn)
		{
			return false;
		}

		if(AActor* ParentActor = FTEDSActorOutlinerMode::GetActorFromRowHandle(TedsOutlinerImpl->GetStorage(), RepresentingWorld, ParentRowHandle))
		{
			if (const FSceneOutlinerTreeItemPtr* ParentItem = Items.Find(ParentActor))
			{
				OutFoundParent = *ParentItem;
			}
			else if (ParentActor->IsListedInSceneOutliner())
			{
				OutFoundParent = bCreate ? CreateItemForActor(ParentActor, true) : nullptr;
			}

			// We return true as long as we found the parent in TEDS - even if we don't actually want to create the actor item yet
			return true;
		}
		
		return false;
	};

	FSceneOutlinerTreeItemPtr FoundParent = nullptr;
	
	if(FindOrCreateParentItemForEntity(FoundParent))
	{
		return FoundParent;
	}

	// If this is a generic TEDS item (non actor/non entity) try to find its parent
	if(const FTedsOutlinerTreeItem* TedsTreeItem = Item.CastTo<FTedsOutlinerTreeItem>())
	{
		const ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();
		const RowHandle ParentRowHandle = TedsOutlinerImpl->GetParentRow(TedsTreeItem->GetRowHandle());

		if(!Storage->IsRowAvailable(ParentRowHandle))
		{
			return nullptr;
		}
		
		// Check if the parent already exists by looking up using the row handle
		const FSceneOutlinerTreeItemPtr* ParentItem = Items.Find(ParentRowHandle);

		// If the parent wasn't found through the row handle - it could still exist indexed by the actor instead if it is an entity or actor
		if(!ParentItem)
		{
			const AActor* ActorParent = FTEDSActorOutlinerMode::GetActorFromRowHandle(TedsOutlinerImpl->GetStorage(),
				RepresentingWorld, ParentRowHandle);

			if(ActorParent)
			{
				ParentItem = Items.Find(ActorParent);
			}
		}

		if(ParentItem)
		{
			return *ParentItem;
		}
		else if(bCreate)
		{
			return Mode->CreateItemFor<FTedsOutlinerTreeItem>(
				FTedsOutlinerTreeItem(ParentRowHandle, TedsOutlinerImpl), true);
		}

		// If we have gotten here it is safe to assume there is no parent since this is an FTypedElementOutlinerTreeItem which
		// does not include actors and entities
		return nullptr;
	}
	
	// TODO: Entities can still have folders or the root item (level) as parents, so we have to rely on the old implementation
	// for those until they are added to TEDS and properly supporting containing entities. Otherwise we could early out if
	// FindOrCreateParentItemForEntity() returned nullptr
	return FActorHierarchy::FindOrCreateParentItem(Item, Items, bCreate);
}

void FTEDSActorOutlinerHierarchy::CreateTEDSItems(UWorld* World, TArray<FSceneOutlinerTreeItemPtr>& OutItems) const
{
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = TedsOutlinerImpl->GetStorage();

	// Actor Items
	DirectQueryCallback RowCollector = CreateDirectQueryCallbackBinding(
	[this, &OutItems, World](IDirectQueryContext& Context, FTypedElementUObjectColumn* ActorColumns, const FTypedElementWorldColumn* WorldColumns)
	{
		TConstArrayView<RowHandle> Rows = Context.GetRowHandles();
		uint32 RowCount = Context.GetRowCount();

		TArray<TNotNull<AActor*>> Actors;
		TArray<RowHandle> ActualRows;
		TArray<UWorld*> ActorWorlds;

		for(uint32 RowIndex = 0; RowIndex < RowCount; ++RowIndex)
		{
			if(AActor* Actor = Cast<AActor>(ActorColumns[RowIndex].Object))
			{
				Actors.Add(Actor);
				ActualRows.Add(Rows[RowIndex]);
				ActorWorlds.Add(WorldColumns[RowIndex].World.Get());
			}
		}
		
		CreateActorItems(World, ActualRows, Actors, OutItems, ActorWorlds);
	});
		
	DataStorage->RunQuery(ActorRowHandlesQuery, RowCollector);

	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		DirectQueryCallback EntityRowCollector = CreateDirectQueryCallbackBinding(
		[this, World, &OutItems](IDirectQueryContext& Context, FTypedElementUObjectColumn* Objects, const FTypedElementWorldColumn* WorldColumns)
		{
			TConstArrayView<RowHandle> Rows = Context.GetRowHandles();
			uint32 RowCount = Context.GetRowCount();

			TArray<TNotNull<AActor*>> EntityActors;
			TArray<RowHandle> ActualRows;
			TArray<UWorld*> ActorWorlds;

			for(uint32 RowIndex = 0; RowIndex < RowCount; ++RowIndex)
			{
				if (AEntityProxyActor* ActorProxy = ALevelEntity::GetEntityProxyFromUObject(Objects[RowIndex].Object.Get()))
				{
					EntityActors.Add(ActorProxy);
					ActualRows.Add(Rows[RowIndex]);
					ActorWorlds.Add(WorldColumns[RowIndex].World.Get());
				}
			}
			
			CreateActorItems(World, ActualRows, EntityActors, OutItems, ActorWorlds);
		});
			
		DataStorage->RunQuery(EntityRowHandlesQuery, EntityRowCollector);
	}
}

void FTEDSActorOutlinerHierarchy::CreateActorItems(UWorld* World, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows, TArray<TNotNull<AActor*>> Actors,
	TArray<FSceneOutlinerTreeItemPtr>& OutItems, TArray<UWorld*> ActorWorlds) const
{
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		// Make sure the actor is in the world we are viewing
		if (ActorWorlds[Index] != RepresentingWorld.Get())
		{
			continue;
		}

		// Level Instance check in case we are editing one currently
		if (!CheckLevelInstanceEditing(World, Actors[Index]))
		{
			continue;
		}

		if(Actors[Index]->IsListedInSceneOutliner())
		{
			FSceneOutlinerTreeItemPtr TreeItem = Mode->CreateItemFor<FTEDSActorOutlinerTreeItem>(FTEDSActorOutlinerTreeItem(Rows[Index], Actors[Index], TedsOutlinerImpl), false);

			InsertActorItemAndCreateComponents(Actors[Index], TreeItem, OutItems);
		}
	}
}

void FTEDSActorOutlinerHierarchy::OnActorAddedToTEDS(UE::Editor::DataStorage::RowHandle RowHandle, AActor* Actor, const UWorld* World)
{
	if (RowHandle != UE::Editor::DataStorage::InvalidRowHandle && Actor != nullptr && RepresentingWorld.Get() == World)
	{
		// TEDS-Outliner TODO: Mode->CreateItemFor already checks IsActorDisplayable, but that is after the tree item has already been created
		// which calls FActorTreeItem::UpdateDisplayStringInternal first which can be expensive for actors we don't even want to show in the Outliner.
		// This is a quick optimization but long term bListedInOutliner should be synced as a tag in TEDS so our queries can completely ignore items
		// without that tag
		if (Actor->IsListedInSceneOutliner())
		{
			FSceneOutlinerHierarchyChangedData EventData;
			EventData.Type = FSceneOutlinerHierarchyChangedData::Added;
			EventData.Items.Add(Mode->CreateItemFor<FTEDSActorOutlinerTreeItem>(FTEDSActorOutlinerTreeItem(RowHandle, Actor, TedsOutlinerImpl)));
			HierarchyChangedEvent.Broadcast(EventData);
		}
	}
}

void FTEDSActorOutlinerHierarchy::OnActorRemovedFromTEDS(const AActor* Actor, const UWorld* World)
{
	if (Actor != nullptr && RepresentingWorld.Get() == World)
	{
		FSceneOutlinerHierarchyChangedData EventData;
		EventData.Type = FSceneOutlinerHierarchyChangedData::Removed;
		EventData.ItemIDs.Add(Actor);
		HierarchyChangedEvent.Broadcast(EventData);
	}
}

void FTEDSActorOutlinerHierarchy::OnLevelActorAdded(AActor* InActor)
{
	return; // This is handled by a TEDS Observer
}

void FTEDSActorOutlinerHierarchy::OnLevelActorDeleted(AActor* InActor)
{
	return; // This is handled by a TEDS Observer
}

void FTEDSActorOutlinerHierarchy::OnLevelActorAttached(AActor* InActor, const AActor* InParent)
{
	// TEDS-Outliner TODO: TEDS currently doesn't have hierarchy data so we fallback to the old implementation
	FActorHierarchy::OnLevelActorAttached(InActor, InParent);
}

void FTEDSActorOutlinerHierarchy::OnLevelActorDetached(AActor* InActor, const AActor* InParent)
{
	// TEDS-Outliner TODO: TEDS currently doesn't have hierarchy data so we fallback to the old implementation
	FActorHierarchy::OnLevelActorDetached(InActor, InParent);
}

void FTEDSActorOutlinerHierarchy::OnLoadedActorAdded(AActor& InActor)
{
	// Adding the item should be handled by a TEDS Observer, we simply need to remove the actor desc
	RemoveActorDesc(InActor);
}

void FTEDSActorOutlinerHierarchy::OnLoadedActorRemoved(AActor& InActor)
{
	// Removing the item should be handled by a TEDS Observer, we simply need to add the actor desc
	AddActorDesc(InActor);
}

void FTEDSActorOutlinerHierarchy::OnLevelAdded(ULevel* InLevel, UWorld* InWorld)
{
	return; // This is handled by a TEDS Observer
}

void FTEDSActorOutlinerHierarchy::OnLevelRemoved(ULevel* InLevel, UWorld* InWorld)
{
	if (InLevel != nullptr && RepresentingWorld.Get() == InWorld)
	{
		// Removing the actors should be handled by a TEDS Observer, we simply remove actor folders
		RemoveLevelActorFolders(InLevel, InWorld);
	}
}

FSceneOutlinerTreeItemPtr FTEDSActorOutlinerHierarchy::CreateItemForActor(AActor* InActor, bool bForce) const
{
	UE::Editor::DataStorage::RowHandle RowHandle = TedsOutlinerImpl->GetStorageCompatibility()->FindRowWithCompatibleObject(InActor);

	return Mode->CreateItemFor<FTEDSActorOutlinerTreeItem>(FTEDSActorOutlinerTreeItem(RowHandle, InActor, TedsOutlinerImpl), bForce);
}

FSceneOutlinerTreeItemPtr FTEDSActorOutlinerHierarchy::CreateItemForFolder(const FFolder& InFolder, const TWeakObjectPtr<UWorld>& InWorld,
	bool bForce) const
{
	using namespace UE::Editor::DataStorage;

	return FActorHierarchy::CreateItemForFolder(InFolder, InWorld, bForce);
}

void FTEDSActorOutlinerHierarchy::OnActorMoved(const AActor* InActor, const UWorld* World) const
{
	if (InActor != nullptr && RepresentingWorld.Get() == World)
	{
		FSceneOutlinerHierarchyChangedData EventData;
		EventData.Type = FSceneOutlinerHierarchyChangedData::Moved;
		EventData.ItemIDs.Add(InActor);
		HierarchyChangedEvent.Broadcast(EventData);
	}
}

void FTEDSActorOutlinerHierarchy::RegisterQueries()
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();

	// Queries to get all actors and entities. 
	FQueryDescription ActorQueryDesc =
		Select()
			.ReadWrite<FTypedElementUObjectColumn>()
			.ReadOnly<FTypedElementWorldColumn>()
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Where()
			.None<FHideRowFromUITag>()
		.Compile();

	FQueryDescription EntityQueryDesc =
		Select()
			.ReadWrite<FTypedElementUObjectColumn>()
			.ReadOnly<FTypedElementWorldColumn>()
		.Where()
			.All<FEntityTag>()
			.None<FHideRowFromUITag>()
		.Compile();

	// Append any filter queries
	TedsOutlinerImpl->AppendExternalQueries(ActorQueryDesc);
	TedsOutlinerImpl->AppendExternalQueries(EntityQueryDesc);

	ActorRowHandlesQuery = Storage->RegisterQuery(MoveTemp(ActorQueryDesc));
	EntityRowHandlesQuery = Storage->RegisterQuery(MoveTemp(EntityQueryDesc));

	auto AddEntityCallback = [this](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn, const FTypedElementWorldColumn& WorldColumn)
	{
		if(!RepresentingWorld.IsValid())
		{
			return;
		}

		if (AEntityProxyActor* ActorProxy = ALevelEntity::GetEntityProxyFromUObject(ObjectColumn.Object.Get()))
		{
			OnActorAddedToTEDS(Row, ActorProxy, WorldColumn.World.Get());
		}
	};

	auto RemoveEntityCallback = [this](IQueryContext& Context, const FTypedElementUObjectColumn* Objects, const FTypedElementWorldColumn* Worlds)
	{
		if (!RepresentingWorld.IsValid())
		{
			return;
		}

		for (uint32 RowIndex = 0; RowIndex < Context.GetRowCount(); RowIndex++)
		{
			// As this is called on an entity that is in the process of being destroyed, the callback may be called when
			// the object is already marked to be killed.
			// We use ALevelEntity::GetEntityProxyFromUObject() when the entity is removed during a verse recompile,
			// And this is safe because ALevelEntity::GetEntityProxyFromUObject() handles the case that the entity is in the processs of being reinstantiated
			if(AEntityProxyActor* ActorProxy = ALevelEntity::GetEntityProxyFromUObject(Objects[RowIndex].Object.GetEvenIfUnreachable()))
			{
				OnActorRemovedFromTEDS(ActorProxy, Worlds[RowIndex].World.Get());
			}
		}			
	};
	
	// Query to track when an entity is created
	FQueryDescription TempQueryDescription =
		Select(
				TEXT("Add Entity to Outliner"),
				FObserver::OnAdd<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				AddEntityCallback)
		.Where()
			.All<FEntityTag>()
			.None<FHideRowFromUITag>()
		.Compile();

	TedsOutlinerImpl->AppendExternalQueries(TempQueryDescription);
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));
	
	// Query to track when an entity is deleted
	TempQueryDescription =
		Select(
			TEXT("Remove Entity from Outliner"),
			FObserver::OnRemove<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
			RemoveEntityCallback)
		.Where()
			.All<FEntityTag>()
			.None<FHideRowFromUITag>()
		.Compile();

	TedsOutlinerImpl->AppendExternalQueries(TempQueryDescription);
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an entity is hidden
	TempQueryDescription =
		Select(
			TEXT("Hide Entity from Outliner"),
			FObserver::OnAdd<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			RemoveEntityCallback)
		.Where()
			.All<FEntityTag>()
		.Compile();

	// Don't add this to the TedsOutlinerImpl, because it already has a FHideRowFromUITag filter that would result in conflicts.
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an entity is unhidden
	TempQueryDescription =
		Select(
				TEXT("Unhide Entity from Outliner"),
				FObserver::OnRemove<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
				AddEntityCallback)
		.Where()
			.All<FEntityTag>()
		.Compile();
	
	// Don't add this to the TedsOutlinerImpl, because it already has a FHideRowFromUITag filter that would result in conflicts.
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an actor is created
	TempQueryDescription =
		Select(
			TEXT("Add Actor to Outliner"),
			FObserver::OnAdd<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this](RowHandle Row, FTypedElementUObjectColumn& ActorColumn, const FTypedElementWorldColumn& WorldColumn)
			{
				OnActorAddedToTEDS(Row, Cast<AActor>(ActorColumn.Object), WorldColumn.World.Get());
			})
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Where()
			.None<FHideRowFromUITag>()
		.Compile();
	
	TedsOutlinerImpl->AppendExternalQueries(TempQueryDescription);
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an actor is deleted
	TempQueryDescription =
		Select(
			TEXT("Remove Actor from Outliner"),
			FObserver::OnRemove<FTypedElementClassTypeInfoColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this](FTypedElementUObjectColumn& ActorColumn, const FTypedElementWorldColumn& WorldColumn)
			{
				OnActorRemovedFromTEDS(Cast<AActor>(ActorColumn.Object.GetEvenIfUnreachable()), WorldColumn.World.Get());
			})
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Where()
			.None<FHideRowFromUITag>()
		.Compile();
	
	TedsOutlinerImpl->AppendExternalQueries(TempQueryDescription);
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an actor is hidden
	TempQueryDescription =
		Select(
			TEXT("Hide Actor from Outliner"),
			FObserver::OnAdd<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](FTypedElementUObjectColumn& ActorColumn, const FTypedElementWorldColumn& WorldColumn)
			{
				OnActorRemovedFromTEDS(Cast<AActor>(ActorColumn.Object.GetEvenIfUnreachable()), WorldColumn.World.Get());
			})
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Compile();

	// Don't add this to the TedsOutlinerImpl, because it already has a FHideRowFromUITag filter that would result in conflicts.
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an actor is unhidden
	TempQueryDescription =
		Select(
			TEXT("Unhide Actor from Outliner"),
			FObserver::OnRemove<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](RowHandle Row, FTypedElementUObjectColumn& ActorColumn, const FTypedElementWorldColumn& WorldColumn)
			{
				OnActorAddedToTEDS(Row, Cast<AActor>(ActorColumn.Object), WorldColumn.World.Get());
			})
		.From(StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
		.Compile();
	
	// Don't add this to the TedsOutlinerImpl, because it already has a FHideRowFromUITag filter that would result in conflicts.
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));
	
	// Query to track when an actor is detached from its parent in TEDS
	TempQueryDescription =
		Select(
			TEXT("Parent Detached"),
			FObserver::OnRemove<FTableRowParentColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this](RowHandle Row, const FTypedElementWorldColumn& WorldColumn)
			{
				OnActorMoved(
					FTEDSActorOutlinerMode::GetActorFromRowHandle(TedsOutlinerImpl->GetStorage(), RepresentingWorld, Row),
					WorldColumn.World.Get());
			})
		.Where()
			.All<FTableRowParentColumn>()
			.None<FHideRowFromUITag>()
		.Compile();
	
	TedsOutlinerImpl->AppendExternalQueries(TempQueryDescription);
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));

	// Query to track when an actor is attached to a parent in TEDS
	TempQueryDescription =
		Select(
			TEXT("Parent Attached"),
			FObserver::OnAdd<FTableRowParentColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this](RowHandle Row, const FTypedElementWorldColumn& WorldColumn)
			{
				OnActorMoved(
					FTEDSActorOutlinerMode::GetActorFromRowHandle(TedsOutlinerImpl->GetStorage(), RepresentingWorld, Row),
					WorldColumn.World.Get());
			})
		.Where()
			.All<FTableRowParentColumn>()
			.None<FHideRowFromUITag>()
		.Compile();

	TedsOutlinerImpl->AppendExternalQueries(TempQueryDescription);
	ObserverQueries.Add(Storage->RegisterQuery(MoveTemp(TempQueryDescription)));
}

void FTEDSActorOutlinerHierarchy::UnregisterQueries()
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();

	Storage->UnregisterQuery(ActorRowHandlesQuery);
	Storage->UnregisterQuery(EntityRowHandlesQuery);
	
	for(const QueryHandle QueryHandle : ObserverQueries)
	{
		Storage->UnregisterQuery(QueryHandle);
	}
}
