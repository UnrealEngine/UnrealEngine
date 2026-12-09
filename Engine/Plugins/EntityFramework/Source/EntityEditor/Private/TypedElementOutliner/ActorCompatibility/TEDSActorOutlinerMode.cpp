// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TEDSActorOutlinerMode.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "TedsActorTableNames.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "DragAndDrop/TedsDragDropOpUtility.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Entity.h"
#include "EntityDragDropGraphEdOp.h"
#include "EntityProxyActor.h"
#include "FolderTreeItem.h"
#include "LevelEditor.h"
#include "LevelEntity.h"
#include "LevelTreeItem.h"
#include "Operations/DragAndDrop/CVars.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "TEDSFolderOutlinerItem.h"
#include "TedsOutlinerItem.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerHierarchy.h"
#include "TypedElementOutliner/ActorCompatibility/TEDSActorOutlinerItem.h"
#include "WorldTreeItem.h"
#include "DragAndDrop/Widgets/WidgetDropHandler.h"

#define LOCTEXT_NAMESPACE "TEDSActorOutlinerMode"

DEFINE_LOG_CATEGORY_STATIC(LogTedsActorOutliner, Log, All);

namespace UE::Editor::TedsActorOutlinerMode::Private
{
	AActor* GetActorInternal(const FTypedElementUObjectColumn* ObjectColumn, TWeakObjectPtr<UWorld> RepresentingWorld)
	{
		// Special case for actors, we can directly return the AActor
		if (AActor* Actor = Cast<AActor>(ObjectColumn->Object))
		{
			if (Actor->GetWorld() == RepresentingWorld.Get())
			{
				return Actor;
			}
		}
		
		return nullptr;
	}

	AActor* GetProxyActorInternal(const FTypedElementUObjectColumn* ObjectColumn, TWeakObjectPtr<UWorld> RepresentingWorld)
	{
		// GetActorFromRowHandle() can be called on an entity that is in the process of being destroyed when columns are removed from it.
		// We use static_cast here because regular Cast<> does not work when the entity is removed during a verse recompile because of inaccurate
		// type information. This is safe because we are only looking at objects with FEntityTag.
		verse::entity* Entity = static_cast<verse::entity*>(ObjectColumn->Object.Get());
			
		if(!ensure(Entity))
		{
			return nullptr;
		}

		// If the entity does not have a world, it means it will not even have an associated proxy actor anyway
		if (const UWorld* World = Entity->GetWorld())
		{
			if (World != RepresentingWorld.Get())
			{
				return nullptr;
			}

			if (ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(Entity))
			{
				if(AEntityProxyActor* ActorProxy = LevelEntity->GetEntityProxyFromEntity(Entity))
				{
					return ActorProxy;
				}
			}
		}

		return nullptr;
	}
}

FTEDSActorOutlinerMode::FTEDSActorOutlinerMode(const FTEDSActorOutlinerModeParams& InParams)
	: FActorBrowsingMode(InParams.SceneOutliner, nullptr)
{
	UE_LOGF(LogTedsActorOutliner, Log, "TEDS-0utliner %ls opened", *InParams.SceneOutliner->GetOutlinerIdentifier().ToString());

	// Create and init the actual model
	TedsOutlinerImpl = MakeShared<UE::Editor::Outliner::FTedsOutlinerImpl>(InParams, this, true /* bHybridMode */);
	TedsOutlinerImpl->Init();

	TedsOutlinerImpl->OnSelectionChanged().AddRaw(this, &FTEDSActorOutlinerMode::OnTedsSelectionChanged);
	TedsOutlinerImpl->IsItemCompatible().BindLambda([](const ISceneOutlinerTreeItem& Item)
	{
		return Item.IsA<UE::Editor::Outliner::FTedsOutlinerTreeItem>() || Item.IsA<FTEDSActorOutlinerTreeItem>();
	});

	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();

	const UScriptStruct* ActorTableTag = Storage->GetTableInfo(StandardActorTableName).IdTag;
	checkf(ActorTableTag, TEXT("Actor table tag not found. Ensure the table is registered before this query is first built."));

	// Query to re-filter rows when their label changes
	LabelUpdateQuery = Storage->RegisterQuery(
		Select(
			TEXT("Update Row Label in Outliner"),
			FProcessor(EQueryTickPhase::PostPhysics, Storage->GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row, const FTypedElementLabelColumn& LabelColumn, const FTypedElementUObjectColumn& ObjectColumn)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FTEDSActorOutlinerMode::LabelUpdateQuery)
				
				// We don't display items with empty labels in the hybrid mode Outliner
				if(LabelColumn.Label.IsEmpty())
				{
					return;
				}
				
				if (AActor* Actor = GetActorFromContext(Context, Row, ObjectColumn, RepresentingWorld))
				{
					if (!IsActorDisplayable(Actor))
					{
						return;
					}

					FString OldLabel;

					// If the item already existed in the Outliner, grab the old label to check if it actually changed
					if (FSceneOutlinerTreeItemPtr OldItem = SceneOutliner->GetTreeItem(Actor))
					{
						OldLabel = OldItem->GetDisplayString();
					}

					// Force create the item again to update the filtering flags or in case it never existed but matches the filter now
					if (FSceneOutlinerTreeItemPtr Item = CreateItemFor<FTEDSActorOutlinerTreeItem>(
								FTEDSActorOutlinerTreeItem(Row, Actor, TedsOutlinerImpl.ToSharedRef()), true))
					{
						if (Item->GetDisplayString() != OldLabel)
						{
							SceneOutliner->OnItemLabelChanged(Item);
						}
					}
				}
			}
		)
		// Match rows that have either of the sync tags AND are either entities or actors
		.Where((TColumn<FTypedElementSyncBackToWorldTag>() || TColumn<FTypedElementSyncFromWorldTag>())
				&& (TColumn(ActorTableTag) || TColumn<FEntityTag>()))
		.Compile());
	
	TedsOutlinerImpl->AddExternalQuery("HiddenRowsFilter", 
		Storage->RegisterQuery(
			Select()
			.Where()
				.None<FHideRowFromUITag>()
			.Compile()));
}

FTEDSActorOutlinerMode::~FTEDSActorOutlinerMode()
{
	UE_LOGF(LogTedsActorOutliner, Log, "TEDS-Outliner %ls closed", *SceneOutliner->GetOutlinerIdentifier().ToString());
	
	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* Storage = TedsOutlinerImpl->GetStorage())
	{
		Storage->UnregisterQuery(LabelUpdateQuery);
	}
}

void FTEDSActorOutlinerMode::Rebuild()
{
	// FTEDSActorOutlinerHierarchy handles everything we need to rebuild, so we can fallback to the old implementation for now
	FActorBrowsingMode::Rebuild();
}

void FTEDSActorOutlinerMode::OnTedsSelectionChanged(ESelectInfo::Type SelectionType)
{
	// We don't respond to selection changes in TEDS right now on purpose, since FActorBrowsingMode is synced to
	// the level editor's TEv1 selection.
	return;
}

void FTEDSActorOutlinerMode::OnActorsAttached(AActor* ParentActor, TArray<TWeakObjectPtr<AActor>> ChildActors) const
{
	if(!ParentActor)
	{
		return;
	}

	bool bAddedAnyComponents = false;

	for(const TWeakObjectPtr<AActor>& ChildActor : ChildActors)
	{
		if(!ChildActor.IsValid())
		{
			continue;
		}
		
		// Check if any entities were involved in the attachment
		if(const AEntityProxyActor* ChildProxyActor = Cast<AEntityProxyActor>(ChildActor))
		{
			bAddedAnyComponents = true;
		}
	}
	
	// Entity attachment can add components, so the level editor details panel potentially needs an update
	if(bAddedAnyComponents)
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
		LevelEditorModule.BroadcastComponentsEdited();
	}
	
	FActorBrowsingMode::OnActorsAttached(ParentActor, ChildActors);
}

TSharedPtr<FDragDropOperation> FTEDSActorOutlinerMode::CreateDragDropOperation(const FPointerEvent& MouseEvent, const TArray<FSceneOutlinerTreeItemPtr>& InTreeItems) const
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();

	// This is a lambda mostly so that we can do early returns instead of deep if-statement nesting
	auto CreateDragOpForEntities = [Storage, &InTreeItems]() -> TSharedPtr<FDragDropOperation>
	{
		// Temp array to store the entities being dragged and their proxies
		TArray<TWeakObjectPtr<verse::entity>> DraggedEntities;
		TArray<TWeakObjectPtr<AActor>> DraggedProxies;

		for(const FSceneOutlinerTreeItemPtr& Item : InTreeItems)
		{
			FTEDSActorOutlinerTreeItem* TEDSActorItem = Item->CastTo<FTEDSActorOutlinerTreeItem>();

			// If have any items not in TEDS (e.g folders), return
			if (!TEDSActorItem)
			{
				return nullptr;
			}

			UE::Editor::DataStorage::RowHandle RowHandle = TEDSActorItem->GetRowHandle();
			verse::entity* Entity = UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(Storage, RowHandle);

			// If we have any actors in the drag operation, return
			if (!Entity)
			{
				return nullptr;
			}

			DraggedEntities.Add(Entity);
			DraggedProxies.Add(TEDSActorItem->Actor);
		}

		TSharedRef<UE::FEntityDragDropGraphEdOp> Operation = MakeShared<UE::FEntityDragDropGraphEdOp>();
		Operation->Entities = DraggedEntities;

		// Same kind of initialization as FActorDragDropGraphEdOp (see FActorDragDropGraphEdOp::New)
		Operation->Init({ DraggedProxies });
		Operation->SetupDefaults();
		Operation->Construct();

		return Operation;
	};

	// Special case for dragging only entities
	TSharedPtr<FDragDropOperation> Op = CreateDragOpForEntities();
	if (Op.IsValid())
	{
		return Op;
	}

	// Otherwise do what we would normally do
	return FActorMode::CreateDragDropOperation(MouseEvent, InTreeItems);
}

bool FTEDSActorOutlinerMode::ParseDragDrop(FSceneOutlinerDragDropPayload& OutPayload, const FDragDropOperation& Operation) const
{
	// Parse for outliner items, or if we use teds drop operations, accept the drop without parsing for external data.
	return FActorBrowsingMode::ParseDragDrop(OutPayload, Operation) || UE::Editor::DataStorage::Operations::UseDropOperations();
}

namespace TEDSActorOutlinerMode_Private
{
	static UE::Editor::DataStorage::RowHandle GetTargetRow(const UE::Editor::DataStorage::ICoreProvider& Storage, const ISceneOutlinerTreeItem& DropTarget)
	{
		using namespace UE::Editor::DataStorage;
		if (DropTarget.IsA<FTEDSActorOutlinerTreeItem>())
		{
			return static_cast<const FTEDSActorOutlinerTreeItem&>(DropTarget).GetRowHandle();
		}

		ULevel* Level = nullptr;
		if (DropTarget.IsA<FWorldTreeItem>())
		{
			if (UWorld* World = static_cast<const FWorldTreeItem&>(DropTarget).World.Get())
			{
				Level = World->PersistentLevel;
			}
		}
		else if (DropTarget.IsA<FLevelTreeItem>())
		{
			Level = static_cast<const FLevelTreeItem&>(DropTarget).Level.Get();
		}
		else if (DropTarget.IsA<FFolderTreeItem>())
		{
			const FFolder Folder = static_cast<const FFolderTreeItem&>(DropTarget).GetFolder();
			if (Folder.GetPath() == FFolder::GetEmptyPath()) // Entities don't support folders, but empty folders are just wrappers for the root object.
			{
				Level = Folder.GetRootObjectAssociatedLevel();
			}
		}

		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		return Level && Compatibility ? Compatibility->FindRowWithCompatibleObject(Level) : InvalidRowHandle;
	}

	static void SelectRows(UE::Editor::DataStorage::ICoreProvider& Storage, UTypedElementSelectionSet& SelectionSet,
		UE::Editor::DataStorage::FRowHandleArray RowsToSelect)
	{
		using namespace UE::Editor::DataStorage;

		if (RowsToSelect.IsEmpty())
		{
			return;
		}
		
		// Select next tick, so that all columns have been set and updated.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Storage = &Storage, WeakSelectionSet = TWeakObjectPtr(&SelectionSet), RowsToSelect = MoveTemp(RowsToSelect)](float)
			{
				if (UTypedElementSelectionSet* SelectionSet = WeakSelectionSet.Get())
				{
					TArray<FTypedElementHandle> Elements;
					Elements.Reserve(RowsToSelect.Num());
					for (RowHandle Row : RowsToSelect.GetRows())
					{
						Compatibility::FTypedElementColumn* Column = Storage->GetColumn<Compatibility::FTypedElementColumn>(Row);
						if (!Column || !Column->Handle)
						{
							continue;
						}
						
						Elements.Add(Column->Handle);
					}
					SelectionSet->SetSelection(Elements, {});
				}
				return false;
			}));
	}
}

FSceneOutlinerDragValidationInfo FTEDSActorOutlinerMode::ValidateExternalDrop(const ISceneOutlinerTreeItem& DropTarget, const FDragDropOperation& Operation) const
{
	using namespace UE::Editor::DataStorage;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (UDropOperationSystem* DropSystem = Storage->FindFactory<UDropOperationSystem>())
		{
			FRowHandleArray SourceRows;
			if (DragAndDrop::GetRowsFromData(SourceRows, Operation) && !SourceRows.IsEmpty())
			{
				RowHandle TargetRow = TEDSActorOutlinerMode_Private::GetTargetRow(*Storage, DropTarget);
				if (TargetRow != InvalidRowHandle)
				{
					bool bResult = false;
					FText Description;
				
					FRowHandleArray InputRows;
					if (DropSystem->CreateInputRows(InputRows, SourceRows.GetRows(), TargetRow, true))
					{
						ON_SCOPE_EXIT{ DropSystem->RemoveInputRows(InputRows.GetRows()); };
						
						bResult = DropSystem->Test(InputRows.GetRows()) == InputRows.Num();
						for (RowHandle InputRow : InputRows.GetRows())
						{
							// Find an error text when we failed and a success text if we succeeded.
							if (bResult != Storage->HasColumns<Operations::FTestResultTag>(InputRow))
							{
								continue;
							}
		
							Description = Operations::Utilities::GetDescription(*Storage, InputRow);
							if (!Description.IsEmpty())
							{
								break;
							}
						}
					}
					
					return { bResult ? ESceneOutlinerDropCompatibility::Compatible : ESceneOutlinerDropCompatibility::Incompatible, MoveTemp(Description) };
				}
			}			
		}
	}
	return { ESceneOutlinerDropCompatibility::Incompatible, LOCTEXT("DropUnsupported", "Drop operation is unsupported.") };
}

void FTEDSActorOutlinerMode::OnExternalDrop(const ISceneOutlinerTreeItem& DropTarget, const FDragDropOperation& Operation) const
{
	using namespace UE::Editor::DataStorage;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (UDropOperationSystem* DropSystem = Storage->FindFactory<UDropOperationSystem>())
		{
			FRowHandleArray SourceRows;			
			if (DragAndDrop::GetRowsFromData(SourceRows, Operation) && !SourceRows.IsEmpty())
			{
				RowHandle TargetRow = TEDSActorOutlinerMode_Private::GetTargetRow(*Storage, DropTarget);
				if (TargetRow != InvalidRowHandle)
				{
					FRowHandleArray InputRows;
					if (DropSystem->CreateInputRows(InputRows, SourceRows.GetRows(), TargetRow, true))
					{
						ON_SCOPE_EXIT{ DropSystem->RemoveInputRows(InputRows.GetRows()); };
						
						FScopedTransaction Transaction(LOCTEXT("Transaction_Drop", "Drop on Outliner."));
						if (DropSystem->Apply(InputRows.GetRows()) != InputRows.Num())
						{
							UE::Editor::FWidgetDropHandler::ShowErrorNotifications(*Storage, InputRows.GetRows());
						}

						if (USelection* Selection = GEditor->GetSelectedActors())
						{
							if (UTypedElementSelectionSet* SelectionSet = Selection->GetElementSelectionSet())
							{
								// After the drop execution, collect all created objects to select them.
								FRowHandleArray CreatedRows;
								for (RowHandle InputRow : InputRows.GetRows())
								{
									if (const Operations::FResultColumn* Column = Storage->GetColumn<Operations::FResultColumn>(InputRow))
									{
										CreatedRows.Append(Column->Value.Created.GetRows());
									}
								}
								
								TEDSActorOutlinerMode_Private::SelectRows(*Storage, *SelectionSet, MoveTemp(CreatedRows));
							}
						}
					}
				}
			}
		}
	}
}

FSceneOutlinerDragValidationInfo FTEDSActorOutlinerMode::ValidateDrop(const ISceneOutlinerTreeItem& DropTarget,
	const FSceneOutlinerDragDropPayload& Payload) const
{
	if (Payload.DraggedItems.IsEmpty() && UE::Editor::DataStorage::Operations::UseDropOperations())
	{
		return ValidateExternalDrop(DropTarget, Payload.SourceOperation);
	}
	
	using namespace UE::Editor::DataStorage;
	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();

	FText ErrorMsg;
	// We currently don't support drag/drop for the actor bridge component
	if(!ValidateActorBridgeDragDrop(DropTarget, Payload, ErrorMsg))
	{
		return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric,
				ErrorMsg);
	}

	// Is our drop target an entity
	bool bDroppingOntoEntity = false;

	// Check if we are dropping onto an FTEDSActorOutlinerTreeItem, which can only be an entity or an actor
	if(const FTEDSActorOutlinerTreeItem* TEDSActorDropTarget = DropTarget.CastTo<FTEDSActorOutlinerTreeItem>())
	{
		const RowHandle DropTargetRowHandle = TEDSActorDropTarget->GetRowHandle();
		const verse::entity* DropEntity = UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(Storage, DropTargetRowHandle);

		// If the drop target is an entity, we only allow the drop if we are dragging ONLY entities
		if(DropEntity)
		{
			if (!Payload.SourceOperation.IsOfType<UE::FEntityDragDropGraphEdOp>())
			{
				return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric,
					LOCTEXT("CantDropNonEntitiesOntoEntity", "Entities can only parent other entities."));
			}

			const UE::FEntityDragDropGraphEdOp& EntityOp = static_cast<const UE::FEntityDragDropGraphEdOp&>(Payload.SourceOperation);

			if(!UE::SceneGraphEditorUtil::ValidateEntityDrop(DropEntity, EntityOp.Entities, &ErrorMsg))
			{
				return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric,
					ErrorMsg);
			}
			
			bDroppingOntoEntity = true;
		}
		
	}

	// Check if we have an entity in the dragged items
	bool bDragContainsEntities = false;
	{
		TArray<FTEDSActorOutlinerTreeItem*> TEDSActorDraggedItems = Payload.Get<FTEDSActorOutlinerTreeItem>();
		for(const FTEDSActorOutlinerTreeItem* TEDSActorItem : TEDSActorDraggedItems)
		{
			const RowHandle DragItemRowHandle = TEDSActorItem->GetRowHandle();
			if(UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(Storage, DragItemRowHandle))
			{
				bDragContainsEntities = true;
				break;
			}
		}
	}

	// If the drag contains entities but we are not dropping onto an entity, we need to validate the drop more
	if(bDragContainsEntities && !bDroppingOntoEntity)
	{
		// Dropping onto the root item to detach from parent is valid
		bool bIsValidEntityDrag = DropTarget.IsA<FWorldTreeItem>() || DropTarget.IsA<FLevelTreeItem>();

		// Dropping an entity onto a folder is not valid, unless the folder has no path which is what is used to represent a drop into empty area
		// to detach from parent
		if(const FFolderTreeItem* FolderItem = DropTarget.CastTo<FFolderTreeItem>())
		{
			const FFolder DestinationPath = FolderItem->GetFolder();
			bIsValidEntityDrag = DestinationPath.IsNone();
		}

		if(!bIsValidEntityDrag)
		{
			return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric,
					LOCTEXT("CantDropEntitiesOntoActor", "Entities can only be children of other entities."));
		}
	}

	//TODO: We let the super class handle the rest of the dropping through proxies for now, but eventually this should go through TEDS or entities directly
	return FActorBrowsingMode::ValidateDrop(DropTarget, Payload);
}

void FTEDSActorOutlinerMode::OnDrop(ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload,
	const FSceneOutlinerDragValidationInfo& ValidationInfo) const
{
	if (Payload.DraggedItems.IsEmpty() && UE::Editor::DataStorage::Operations::UseDropOperations())
	{
		if (ValidationInfo.IsValid())
		{
			OnExternalDrop(DropTarget, Payload.SourceOperation);
		}
		return;
	}
	FActorBrowsingMode::OnDrop(DropTarget, Payload, ValidationInfo);
}

void FTEDSActorOutlinerMode::OnEditPasteActorsEnd()
{
	// FActorBrowsingMode::OnEditPasteActorsEnd() handles pasting any copied folders and parenting any copied actors to the new folder, but TEDS registers
	// and adds new actors to the Outliner in a callback after all of this is called so the new actor is skipped and not parented correctly. We avoid this by defering
	// the folder pasting by 1 frame so the actor is added to the TEDS-Outliner first.
	FTSTicker::GetCoreTicker().AddTicker(TEXT("OnEditPasteActorsEnd"), 0.0f, [this](float DeltaTime)
	{
		FActorBrowsingMode::OnEditPasteActorsEnd();
		return false;
	});
}

void FTEDSActorOutlinerMode::OnDuplicateActorsEnd()
{
	// FActorBrowsingMode::OnDuplicateActorsEnd() handles duplicating any folders and parenting any duplicated actors to the new folder, but TEDS registers
	// and adds new actors to the Outliner in a callback after all of this is called so the new actor is skipped and not parented correctly. We avoid this by defering
	// the folder duplication by 1 frame so the actor is added to the TEDS-Outliner first.
	FTSTicker::GetCoreTicker().AddTicker(TEXT("OnEditPasteActorsEnd"), 0.0f, [this](float DeltaTime)
	{
		FActorBrowsingMode::OnDuplicateActorsEnd();
		return false;
	});
}

bool FTEDSActorOutlinerMode::IsActorDisplayable(const AActor* InActor) const
{
	bool bDisplayActor = FActorBrowsingMode::IsActorDisplayable(InActor);

	// Proxy Actors are transient, but we don't want to hide entities if the "Hide Temporary Actors" filter is enabled by the user which uses legacy
	// code and ends up going through the proxy instead of the entity directly.
	if(!bDisplayActor)
	{
		if(InActor != nullptr && InActor->IsA(AEntityProxyActor::StaticClass()) && !SceneOutliner->GetSharedData().bShowTransient)
		{
			bDisplayActor = true;
		}
	}

	return bDisplayActor;
}

int32 FTEDSActorOutlinerMode::GetTypeSortPriority(const ISceneOutlinerTreeItem& Item) const
{
	// We are simply going to show any generic items at the end for now
	// TEDS-Outliner TODO: Once we adding sorting support this can use that
	if(Item.IsA<UE::Editor::Outliner::FTedsOutlinerTreeItem>())
	{
		return EItemSortOrder::Actor + 1; 
	}
	
	return FActorBrowsingMode::GetTypeSortPriority(Item);
}

bool FTEDSActorOutlinerMode::CanRenameItem_Internal(const ISceneOutlinerTreeItem& Item) const
{
	using namespace UE::Editor::DataStorage;
	RowHandle RowHandle = InvalidRowHandle;

	if (const FTEDSActorOutlinerTreeItem* TedsActorItem = Item.CastTo<FTEDSActorOutlinerTreeItem>())
	{
		RowHandle = TedsActorItem->GetRowHandle();
	}
	
	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();
	
	// Disallow renaming any child entities that belong to prefabs
	if (Storage->IsRowAvailable(RowHandle) && Storage->HasColumns<FEntityTag>(RowHandle))
	{
		if (const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(RowHandle))
		{
			verse::entity* Entity = Cast<verse::entity>(ObjectColumn->Object);
			if (ensureMsgf(Entity, TEXT("Expected an entity since the row has FEntityTag")))
			{
				return UE::SceneGraphUtil::CanRenameEntity(Entity);
			}
		}
	}

	return true;
}

bool FTEDSActorOutlinerMode::CanRenameItem(const ISceneOutlinerTreeItem& Item) const
{
	// We don't want to return !CanRenameItem_Internal because we need to check FActorBrowsingMode::CanRenameItem even if it returns true
	if (!CanRenameItem_Internal(Item))
	{
		return false;
	}
	
	return FActorBrowsingMode::CanRenameItem(Item);
}

bool FTEDSActorOutlinerMode::CanExecuteRename()
{
	const FSceneOutlinerItemSelection& Selection = SceneOutliner->GetSelection();
	if (Selection.Num() == 1)
	{
		if (FSceneOutlinerTreeItemPtr ItemToRename = Selection.SelectedItems[0].Pin())
		{
			if (!CanRenameItem_Internal(*ItemToRename))
			{
				return false;
			}
		}
	}
	
	return FActorBrowsingMode::CanExecuteRename();
}

void FTEDSActorOutlinerMode::Tick()
{
	TedsOutlinerImpl->Tick();
	FActorBrowsingMode::Tick();
}

bool FTEDSActorOutlinerMode::ValidateActorBridgeDragDrop(const ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload, FText& OutErrorMsg) const
{
	/* Helper lambda to check if the given item is an actor inside a bridge component
	 *  TODO: We could probably have a column on bridge actors instead to check (which would need to be done from an external source somehow)
	 */
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = TedsOutlinerImpl->GetStorage();
	ICompatibilityProvider* StorageCompatibility = TedsOutlinerImpl->GetStorageCompatibility();

	auto IsItemPartOfBridgeComponent = [Storage, StorageCompatibility] (const FTEDSActorOutlinerTreeItem* Item)
	{
		UE::Editor::DataStorage::RowHandle RowHandle = Item->GetRowHandle();

		if(const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(RowHandle))
		{
			// Iterate upwards until we get to the root actor
			if (const AActor* Actor = Cast<AActor>(ObjectColumn->Object))
			{
				const AActor* ParentActor = Actor->GetAttachParentActor();

				while (ParentActor)
				{
					Actor = ParentActor;
					ParentActor = ParentActor->GetAttachParentActor();
				}

				// Find the row handle for the root actor
				const UE::Editor::DataStorage::RowHandle RootActorRowHandle = StorageCompatibility->FindRowWithCompatibleObject(Actor);

				// Check if the root actor in this hierarchy has a parent in TEDS
				if (const FTableRowParentColumn* ParentColumn = Storage->GetColumn<FTableRowParentColumn>(RootActorRowHandle))
				{
					// Grab the parent row handle, and check if it is an entity
					UE::Editor::DataStorage::RowHandle ParentEntityRowHandle = ParentColumn->Parent;

					if (Storage->HasColumns<FEntityTag>(ParentEntityRowHandle))
					{
						return true;
					}
				}
			}
		}

		return false;
	};

	// If we are dropping onto an actor owned by the bridge component we don't allow the operation
	if(const FTEDSActorOutlinerTreeItem* TEDSActorDropTarget = DropTarget.CastTo<FTEDSActorOutlinerTreeItem>())
	{
		if(IsItemPartOfBridgeComponent(TEDSActorDropTarget))
		{
			OutErrorMsg = LOCTEXT("CantDropOntoBridgeActor", "Cannot drop into a hierarchy owned by an actor bridge component");
			return false;
		}
	}

	// If our drag contains an actor owned by the bridge component we don't allow the operation
	TArray<FTEDSActorOutlinerTreeItem*> TEDSActorDraggedItems = Payload.Get<FTEDSActorOutlinerTreeItem>();

	for(const FTEDSActorOutlinerTreeItem* TEDSActorDraggedItem : TEDSActorDraggedItems)
	{
		if(IsItemPartOfBridgeComponent(TEDSActorDraggedItem))
		{
			OutErrorMsg = LOCTEXT("CantDragBridgeActor", "Actors part of a hierarchy owned by an actor bridge component cannot be dragged out");
			return false;
		}
	}

	return true;
}

void FTEDSActorOutlinerMode::OnActorLabelChanged(AActor* ChangedActor)
{
	// This is handled by a TEDS Processor now
	return;
}

TUniquePtr<ISceneOutlinerHierarchy> FTEDSActorOutlinerMode::CreateHierarchy()
{
	TUniquePtr<FTEDSActorOutlinerHierarchy> ActorHierarchy(new FTEDSActorOutlinerHierarchy(this, RepresentingWorld, TedsOutlinerImpl.ToSharedRef()));

	ActorHierarchy->SetShowingComponents(!bHideComponents);
	ActorHierarchy->SetShowingOnlyActorWithValidComponents(!bHideComponents && bHideActorWithNoComponent);
	ActorHierarchy->SetShowingLevelInstances(!bHideLevelInstanceHierarchy);
	ActorHierarchy->SetShowingUnloadedActors(!bHideUnloadedActors);
	ActorHierarchy->SetShowingEmptyFolders(!bHideEmptyFolders);
	
	return ActorHierarchy;
}

AActor* FTEDSActorOutlinerMode::GetActorFromRowHandle(const UE::Editor::DataStorage::ICoreProvider* Storage, TWeakObjectPtr<UWorld> RepresentingWorld, UE::Editor::DataStorage::RowHandle RowHandle)
{
	using namespace UE::Editor::DataStorage::ActorCompatibility;
	// For entities, we want to go through ALevelEntity to grab the proxy
	if(const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(RowHandle))
	{
		if(!ObjectColumn->Object.IsValid())
		{
			return nullptr;
		}
		
		if (Storage->IsInTable(RowHandle, StandardActorTableName))
		{
			return UE::Editor::TedsActorOutlinerMode::Private::GetActorInternal(ObjectColumn, RepresentingWorld);
		}
		else if(Storage->HasColumns<FEntityTag>(RowHandle))
		{
			return UE::Editor::TedsActorOutlinerMode::Private::GetProxyActorInternal(ObjectColumn, RepresentingWorld);
		}
	}

	return nullptr;
}

AActor* FTEDSActorOutlinerMode::GetActorFromContext(const UE::Editor::DataStorage::IQueryContext& Context, UE::Editor::DataStorage::RowHandle Row, 
	const FTypedElementUObjectColumn& ObjectColumn, TWeakObjectPtr<UWorld> RepresentingWorld)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::ActorCompatibility;
	
	if(!ObjectColumn.Object.IsValid())
	{
		return nullptr;
	}

	if (Context.IsInTable(Row, StandardActorTableName))
	{
		return UE::Editor::TedsActorOutlinerMode::Private::GetActorInternal(&ObjectColumn, RepresentingWorld);
	}
	else if(Context.HasColumn<FEntityTag>())
	{
		return UE::Editor::TedsActorOutlinerMode::Private::GetProxyActorInternal(&ObjectColumn, RepresentingWorld);
	}

	return nullptr;
}

#undef LOCTEXT_NAMESPACE // TEDSActorOutlinerMode
