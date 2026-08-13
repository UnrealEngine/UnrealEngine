// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabToolkit.h"

#include "ActorMode.h"
#include "ActorTreeItem.h"
#include "AssetEditorModeManager.h"
#include "CardLayoutCvar.h"
#include "Columns/EntityIdentificationColumns.h" // FEntityTag
#include "ComponentTreeItem.h"
#include "EditorViewportCommands.h"
#include "EditorViewportTabContent.h"
#include "MeshEntityComponent.h"
#include "ScopedTransaction.h"
#include "EntityPrefabEditorContextMenu.h"
#include "EntityPrefabEditorMenuContext.h"
#include "EntityPrefabEditorViewportClient.h"
#include "EntityPrefabEditorSettings.h"
#include "EntityPrefabThumbnailRenderer.h"
#include "EntityPrefabViewportLayoutEntity.h"
#include "EntityPrefabViewportTabContent.h"
#include "PrefabEditorViewportPrivateColumns.h"
#include "PrefabEditorViewportCapabilityColumns.h"
#include "PrefabEditorViewportContextColumns.h"
#include "Viewports.h"
#include "Widgets/Docking/SDockTab.h"
#include "SEntityPrefabViewport.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Entity.h"
#include "EntityDetails.h"
#include "EntityProxyActor.h"
#include "EntityDetailsFilter.h"
#include "EntityDragDrop.h"
#include "EntityElementPrefabEditorSelectionCustomization.h"
#include "ComponentElementPrefabEditorSelectionCustomization.h"
#include "EntityProxyActorElementSelectionCustomization.h"
#include "EntityTypedElementSupport.h"
#include "Framework/Commands/GenericCommands.h"
#include "ISCSEditorUICustomization.h"
#include "LevelEditor.h"
#include "LevelEntity.h"
#include "LevelTreeItem.h"
#include "WorldTreeItem.h"
#include "FolderTreeItem.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphSubobjectEditorUtil.h"
#include "SceneGraphUtil.h"
#include "SSubobjectBlueprintEditor.h"
#include "SceneOutlinerModule.h"
#include "TedsAlertColumns.h"
#include "TedsFilter.h"
#include "TedsQueryNode.h"
#include "TedsRowHandleSortNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsTableViewerWidgetColumns.h"
#include "TedsTypeInfoUtils.h"
#include "Algo/RemoveIf.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsRelations.h"
#include "SimulationEntity.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "HAL/PlatformApplicationMisc.h"
#include "TransformEntityComponent.h"
#include "Columns/SlateDelegateColumns.h"
#include "Components/AssetComponentHelpers.h"
#include "Editor/Transactor.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Outliner/EntityHierarchy.h"
#include "Outliner/EntityTreeItem.h"
#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"
#include "Widgets/TableViewerWidgetDropHandler.h"
#include "Containers/Ticker.h"
#include "AdvancedPreviewSceneModule.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "TedsEditorCompatibility/Public/Factories/TedsEditorHierarchyFactory.h"
#include "Widgets/TableViewerWidgetDropHandler.h"
#include "Tools/DefaultEdMode.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "EditorInteractiveGizmoManager.h"
#include "EntityNameHelpers.h"
#include "ViewportInteractions/ViewportClickInteraction.h"
#include "ViewportInteractions/ViewportInteractionsUtilities.h"
#include "Engine/Blueprint.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefab.h"
#include "IVerseAccessSpecifierProvider.h"
#include "VerseVM/VVMVerseClass.h"
#include "Widgets/SVerseAccessSpecifierCombo.h"
#include "Widgets/SVerseScopeGrantsList.h"

#define LOCTEXT_NAMESPACE "EntityPrefabToolkit"

const FName FEntityPrefabToolkit::OutlinerTabID(TEXT("EntityPrefabToolkit_Outliner"));
const FName FEntityPrefabToolkit::PreviewSettingsTabID(TEXT("EntityPrefabToolkit_PreviewSettings"));
const FName FEntityPrefabToolkit::ClassSettingsTabID(TEXT("EntityPrefabToolkit_ClassSettings"));

namespace EntityPrefabToolkitLocals
{
	TAutoConsoleVariable<bool> CVarUseMultiSelectInEntityPrefabEditor(
		TEXT("EntityEditor.AllowMultiSelectInPrefabEditor"),
		true,
		TEXT("If true, allows the entity editor for prefab assets to use multiple selection."));

	TAutoConsoleVariable<bool> CvarUseTedsHierarchyViewerInPrefabEditor(
		TEXT("EntityEditor.UseTedsHierarchyViewerInPrefabEditor"),
		true,
		TEXT("If true, uses the generic hierarchy viewer widget in the prefab editor instead of the Outliner."));

	TAutoConsoleVariable<bool> CVarPersistTedsUIRowsInPrefabEditor(
		TEXT("EntityEditor.PersistTedsUIRowsInPrefabEditor"),
		true,
		TEXT("If true, the TEDS Hierarchy Viewer will not remove the Row Widget UI Rows when the Prefab Editor is closed and persist them throughout the editor session."));

	TAutoConsoleVariable<bool> CVarDisconnectLevelEditorHooksInPrefabEditor(
		TEXT("EntityEditor.DisconnectLevelEditorHooks"),
		true,
		TEXT("Disconnects the legacy level editor hooks in the prefab editor.  It appears these shouldn't exist. CVar to enable back just in case"));

	TAutoConsoleVariable<bool> CVarFocusTargetsSubtree(
		TEXT("EntityEditor.FocusTargetsSubtree"),
		true,
		TEXT("When focusing on selection in prefab editor, whether to focus on the individual selected entity, or its entire subtree."));

	TAutoConsoleVariable<float> CVarFocusPointExtents(
		TEXT("EntityEditor.FocusPointExtents"),
		200.f,
		TEXT("When focusing on a point (e.g., an entity without a mesh), the target box will be given extents of this size."));

	TAutoConsoleVariable<bool> CVarUseFavoritesWidgets(
		TEXT("UnifiedFavorites.PrefabEditorOutliner.Widget"),
		false,
		TEXT("Use unified favorites in the Prefab Editor Outliner"));

	TAutoConsoleVariable<bool> CVarUseITFViewportInteractions(
		TEXT("EntityEditor.UseITFViewportInteractions"),
		true,
		TEXT("If true, enables ITF based drag interactions, camera controls, and gizmos in the prefab editor."));

	bool UseTedsHierarchyViewer()
	{
		return CvarUseTedsHierarchyViewerInPrefabEditor->GetBool();
	}
	
	bool PersistTedsUIRowsInPrefabEditor()
	{
		return CVarPersistTedsUIRowsInPrefabEditor->GetBool();
	}

	bool UseFavoriteWidgets()
	{
		return CVarUseFavoritesWidgets->GetBool();
	}

	// Filter function to check whether a row should be displayed in the hierarchy viewer. Visibility toggles are read
	// from UEntityPrefabEditorSettings on every call so updates to the settings take effect on the next refresh.
	bool ShouldDisplayRowInHierarchyViewer(const UE::Editor::DataStorage::ICoreProvider* Storage,
		UE::Editor::DataStorage::RowHandle InRowHandle, 
		const UWorld* InPrefabEditorWorld,
		const UEntityPrefabEditorSettings* Settings)
	{
		using namespace UE::Editor::DataStorage::Queries;
		
		if (const FTypedElementWorldColumn* WorldColumn = Storage->GetColumn<FTypedElementWorldColumn>(InRowHandle))
		{
			if (WorldColumn->World.Get() != InPrefabEditorWorld)
			{
				return false;
			}
		}
		// No world column also means that this entity is not a part of this prefab
		else
		{
			return false;
		}

		// Ghost rows for removed entities/components are gated by their own toggles.
		if (Storage->HasColumns<FPrefabRemovedEntityTag>(InRowHandle))
		{
			return Settings && Settings->bShowRemovedEntitiesInOutliner;
		}
		if (Storage->HasColumns<FPrefabRemovedComponentColumn>(InRowHandle))
		{
			return Settings && Settings->bShowRemovedComponentsInOutliner;
		}

		if (Storage->HasColumns<FEntityComponentTag>(InRowHandle))
		{
			if (!Settings || !Settings->bShowComponentsInOutliner)
			{
				return false;
			}

			if (const FTypedElementUObjectColumn* const ComponentObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(InRowHandle))
			{
				if (const verse::component* const Component = Cast<verse::component>(ComponentObjectColumn->Object.Get()))
				{
					if (Component->Entity)
					{
						const RowHandle OwnerRow = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Component->Entity));
						if (!Storage->IsRowAvailable(OwnerRow))
						{
							return false;
						}
					}
				}
			}
		}

		return true;
	}

	// Currently this information is contained in the Compiler Scope, once it is extracted out, replace this with that
	// functionality 'IsAuthoredByEpic'
	TArray<FString> EpicInternalPrefixes
	{
		"Verse.org",
		"UnrealEngine.com",
		"Fortnite.com"
	};

	bool HaveSingleElementSelection(const TArray<TWeakObjectPtr<verse::entity>>& Selection)
	{
		return Selection.Num() == 1 && Selection[0].IsValid();
	}

	bool ComponentsHaveCommonEntity(const TArray<TWeakObjectPtr<verse::component>>& Selection, verse::entity*& OutCommonEntity)
	{
		OutCommonEntity = nullptr;

		for (const TWeakObjectPtr<verse::component>& WeakComponentPtr : Selection)
		{
			if (!WeakComponentPtr.IsValid())
			{
				OutCommonEntity = nullptr;
				return false;
			}

			if (const TStrongObjectPtr<const verse::component> Component = WeakComponentPtr.Pin())
			{
				verse::entity* const Entity = Component->GetEntity();
				if (OutCommonEntity && Entity != OutCommonEntity)
				{
					OutCommonEntity = nullptr;
					return false;
				}
				OutCommonEntity = Entity;
			}
		}
		return (OutCommonEntity != nullptr);
	}

	TArray<TNotNull<verse::entity*>> UnwrapWeakPointers(const TConstArrayView<TWeakObjectPtr<verse::entity>>& Selection)
	{
		TArray<TNotNull<verse::entity*>> Unwrapped;
		for (TWeakObjectPtr<verse::entity> Entity : Selection)
		{
			if (Entity.IsValid())
			{
				Unwrapped.Add(Entity.Get());
			}
		}
		return Unwrapped;
	}

	class FTedsEditorModeManager : public FAssetEditorModeManager
	{
	public:
		FTedsEditorModeManager(FName SelectionSetName)
		{
			SelectionSet = NewObject<UTypedElementSelectionSet>(GetTransientPackage(), NAME_None, RF_Transactional);
			SelectionSet->SetNameForTedsIntegration(SelectionSetName);

			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				NAME_Actor,
				MakeUnique<FEntityProxyActorElementSelectionCustomization>());

			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				UE::EntityTypedElementSupport::NAME_Entity, 
				MakeUnique<FEntityElementPrefabEditorSelectionCustomization>(SelectionSetName));

			// Register selection customization for both verse::components and UComponents
			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				NAME_Components,
				MakeUnique<FComponentElementPrefabEditorSelectionCustomization>());

			SelectionSet->RegisterInterfaceCustomizationByTypeName(
				UE::EntityTypedElementSupport::NAME_Component,
				MakeUnique<FComponentElementPrefabEditorSelectionCustomization>());

		}

		void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			FAssetEditorModeManager::AddReferencedObjects(Collector);

			Collector.AddReferencedObject(SelectionSet);
		}

		UTypedElementSelectionSet* GetEditorSelectionSet() const override
		{
			return SelectionSet.Get();
		}

	private:
		TObjectPtr<UTypedElementSelectionSet> SelectionSet;
	};

	// A custom query stack node to filter out entities that don't belong to the prefab editor's world (i.e should not be displayed in the hierarchy viewer)
	class FPrefabEditorWorldNode : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		
		FPrefabEditorWorldNode(const UE::Editor::DataStorage::ICoreProvider* InStorage, TSharedRef<IRowNode> InParent, TWeakObjectPtr<UWorld> InWorld)
			: Storage(InStorage)
			, Parent(MoveTemp(InParent))
			, World(MoveTemp(InWorld))
		{
			UpdateRows();
		}
		
		virtual ~FPrefabEditorWorldNode() override = default;
		
		/** Retrieve access to the rows used by this node. */
		virtual UE::Editor::DataStorage::FRowHandleArrayView GetRows() const override
		{
			return Rows.GetRows();
		}
		
		virtual UE::Editor::DataStorage::FRowHandleArray& GetMutableRows() override
		{
			return Rows;
		}
		
		virtual RevisionId GetRevision() const override
		{
			return Revision;
		}
		
		virtual void VisitParents(ParentListCallback Callback) override
		{
			Callback(Parent);
		}

		void UpdateRows()
		{
			Rows.Empty();

			const UEntityPrefabEditorSettings* Settings = GetDefault<UEntityPrefabEditorSettings>();
			for (UE::Editor::DataStorage::RowHandle Row : Parent->GetRows())
			{
				if (ShouldDisplayRowInHierarchyViewer(Storage, Row, World.Get(), Settings))
				{
					Rows.Add(Row);
				}
			}
		}

		// Re-evaluate visibility from current UEntityPrefabEditorSettings and refresh the row set. Called by show-toggle
		// callbacks after the relevant settings field has been written and saved.
		void RefreshVisibility()
		{
			// Update() only refreshes on parent-revision change, so a settings-driven toggle won't otherwise refresh Rows
			UpdateRows();
			// Tell downstream consumers our output changed
			Revision++;
		}

	protected:
		virtual void Update(FTimespan AllottedTime) override
		{
			if (Parent->GetRevision() != CachedParentRevision)
			{
				UpdateRows();
				CachedParentRevision = Parent->GetRevision();
				Revision++;
			}
		}

		RevisionId Revision = 0;
		const UE::Editor::DataStorage::ICoreProvider* Storage;
		TSharedRef<IRowNode> Parent;
		TWeakObjectPtr<UWorld> World;
		UE::Editor::DataStorage::FRowHandleArray Rows;
		RevisionId CachedParentRevision = TNumericLimits<RevisionId>::Max();
	};
}

//----------------------------------------------------------------------//
// FEntityPrefabOutlinerMode
//----------------------------------------------------------------------//
class FEntityPrefabOutlinerMode : public FActorMode
{
public:

	FEntityPrefabOutlinerMode(SSceneOutliner* InSceneOutliner, TWeakPtr<FEntityPrefabToolkit> InEntityPrefabEditorPtr, TWeakObjectPtr<UWorld> InSpecifiedWorldToDisplay = nullptr)
		// Set bCanInteractWithSelectableActoryOnly=false to ignore global interactability of entities (otherwise e.g. editor modes in the level editor could restrict selection).
		: FActorMode(FActorModeParams(InSceneOutliner, InSpecifiedWorldToDisplay, true, true, true, true, false))
		, EntityPrefabEditorPtr(InEntityPrefabEditorPtr)
	{
		FCoreDelegates::OnActorLabelChanged.AddRaw(this, &FEntityPrefabOutlinerMode::OnActorLabelChanged);
	}

	~FEntityPrefabOutlinerMode() override
	{
		FCoreDelegates::OnActorLabelChanged.RemoveAll(this);
	}

	virtual bool IsInteractive() const override
	{
		return true;
	}

	virtual bool CanRenameItem(const ISceneOutlinerTreeItem& Item) const override
	{
		if (!Item.GetParent().IsValid())
		{
			return false;
		}

		// Cannot rename the root entity (it just reverts on saving anyways) or sub-entities that belong to a child prefab
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (const FActorTreeItem* ActorItem = Item.CastTo<FActorTreeItem>())
			{
				if (const AEntityProxyActor* ProxyActor = Cast<AEntityProxyActor>(ActorItem->Actor.Get()))
				{
					verse::entity* Entity = ProxyActor->GetEntity();
					if (!Entity || EntityPrefabEditorPtr.Pin()->IsRootEntity(Entity))
					{
						return false;
					}
					return UE::SceneGraphUtil::CanRenameEntity(Entity);
				}
			}
		}

		return true;
	}

	virtual bool CanRename() const override
	{
		const FSceneOutlinerItemSelection& Selection = SceneOutliner->GetSelection();

		if (Selection.Num() != 1)
		{
			return false;
		}

		if (FSceneOutlinerTreeItemPtr Item = Selection.SelectedItems[0].Pin())
		{
			return CanRenameItem(*Item.Get());
		}

		return false;
	}

	virtual ESelectionMode::Type GetSelectionMode() const override
	{
		return EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool() ? ESelectionMode::Multi : ESelectionMode::Single;
	}

	virtual void OnItemSelectionChanged(FSceneOutlinerTreeItemPtr Item, ESelectInfo::Type SelectionType, const FSceneOutlinerItemSelection& Selection) override
	{
		using namespace UE::Editor::DataStorage;
		if(SelectionType == ESelectInfo::Direct)
		{
			return; // Direct selection means we selected from outside the Outliner i.e through TEDS, so we don't need to redo the column addition
		}

		FScopedTransaction Transaction(LOCTEXT("SelectEntityInOutliner","Select Entity"));
		
		if(AreEditorDataStorageFeaturesEnabled())
		{
			const ICompatibilityProvider* DataStorageCompatibilityInterface = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			bool bSelectedValidItem = false;

			if (EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool())
			{
				if (UE::SceneGraph::AreEntityProxyActorsEnabled())
				{
					TArray<FTypedElementHandle> ElementsToSelect;
					Selection.ForEachItem<FActorTreeItem>([&ElementsToSelect](FActorTreeItem& ActorTreeItem)
					{
						if (AEntityProxyActor* ProxyActor = Cast<AEntityProxyActor>(ActorTreeItem.Actor.Get()))
						{
							ElementsToSelect.Add(UE::EntityTypedElementSupport::AcquireTypedElementHandle(ProxyActor->GetEntity(), true));
						}
					});
					bSelectedValidItem = EntityPrefabEditorPtr.Pin()->GetEditorModeManager().GetEditorSelectionSet()->SetSelection(
						ElementsToSelect, 
						FTypedElementSelectionOptions().SetNameForTEDSIntegration(EntityPrefabEditorPtr.Pin()->GetTEDSSelectionSetName()));
				}
			}
			else if(Item)
			{
				if(FActorTreeItem* ActorTreeItem = Item->CastTo<FActorTreeItem>())
				{
					if (UE::SceneGraph::AreEntityProxyActorsEnabled())
					{
						if(AEntityProxyActor* ProxyActor = Cast<AEntityProxyActor>(ActorTreeItem->Actor.Get()))
						{
							EntityPrefabEditorPtr.Pin()->SelectEntity(ProxyActor->GetEntity());
							bSelectedValidItem = true;
						}
					}
				}
			}
			if(!bSelectedValidItem)
			{
				EntityPrefabEditorPtr.Pin()->SelectEntity(nullptr);
			}
		}
	}
	
	virtual void OnItemDoubleClick(FSceneOutlinerTreeItemPtr Item) override
	{
		// It is safe to assume that the item we are double clicking on is selected
		EntityPrefabEditorPtr.Pin()->FocusOnSelection();
	}
	
	virtual FReply OnKeyDown(const FKeyEvent& InKeyEvent) override
	{
		const FSceneOutlinerItemSelection& Selection = SceneOutliner->GetSelection();

		// The Outliner currently does not support rebindable hotkeys, eventually we need to use the command system to allow Outliner modes
		// to add commands similar to asset editors, but for now this logic is similar to FActorBrowsingMode::OnKeyDown. 
		if (InKeyEvent.GetKey() == EKeys::F2)
		{
			if (Selection.Num() == 1)
			{
				FSceneOutlinerTreeItemPtr ItemToRename = Selection.SelectedItems[0].Pin();

				if (ItemToRename.IsValid() && CanRenameItem(*ItemToRename) && ItemToRename->CanInteract())
				{
					SceneOutliner->SetPendingRenameItem(ItemToRename);
					SceneOutliner->ScrollItemIntoView(ItemToRename);
				}

				return FReply::Handled();
			}
		}

		return FReply::Unhandled();
	}

	void OnActorLabelChanged(AActor* ChangedActor)
	{
		if (!ensure(ChangedActor))
		{
			return;
		}

		if (IsActorDisplayable(ChangedActor) && RepresentingWorld.Get() == ChangedActor->GetWorld())
		{
			// Force create the item otherwise the outliner may not be notified of a change to the item if it is filtered out
			if (FSceneOutlinerTreeItemPtr Item = CreateItemFor<FEntityTreeItem>(ChangedActor, true))
			{
				SceneOutliner->OnItemLabelChanged(Item);
			}
		}
	}

	virtual bool CanSupportDragAndDrop() const override { return true; }
	
	virtual bool ParseDragDrop(FSceneOutlinerDragDropPayload& OutPayload, const FDragDropOperation& Operation) const override
	{
		FActorMode::ParseDragDrop(OutPayload, Operation);
		return true;
	}

	verse::entity* GetRootEntity() const
	{
		TSharedPtr<FEntityPrefabToolkit> Toolkit = EntityPrefabEditorPtr.Pin();
		return Toolkit ? Toolkit->GetRootEntity() : nullptr;
	}
	
	verse::entity* GetTargetEntity(const ISceneOutlinerTreeItem& DropTarget) const
	{
		if (DropTarget.IsA<FEntityTreeItem>())
		{
			if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(static_cast<const FActorTreeItem&>(DropTarget).Actor.Get()))
			{
				return Proxy->GetEntity();
			}
		}
		else if (DropTarget.IsA<FWorldTreeItem>() || DropTarget.IsA<FLevelTreeItem>() || DropTarget.IsA<FFolderTreeItem>())
		{
			return GetRootEntity();
		}
		return nullptr;
	}
	
	FSceneOutlinerDragValidationInfo ValidateExternalDrop(const ISceneOutlinerTreeItem& DropTarget, const FDragDropOperation& Operation) const
	{
		verse::entity* Target = GetTargetEntity(DropTarget);
		if (!Target)
		{
			return { ESceneOutlinerDropCompatibility::Incompatible, LOCTEXT("Drop_InvalidTarget", "Drop target is unsupported.") };
		}

		FText Error;
		if (!UE::Editor::Entity::CanDrop(Target, Operation, &Error))
		{
			return { ESceneOutlinerDropCompatibility::Incompatible, MoveTemp(Error) };
		}
		
		FText Message;
		if (Target == GetRootEntity())
		{
			Message = LOCTEXT("Drop_ValidRoot", "Drop on root.");
		}
		else
		{
			Message = FText::Format(LOCTEXT("Drop_ValidTarget", "Drop on '{0}'."), FText::FromString(DropTarget.GetDisplayString()));
		}
		return { ESceneOutlinerDropCompatibility::Compatible, MoveTemp(Message) };
	}
	
	virtual FSceneOutlinerDragValidationInfo ValidateDrop(const ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload) const override
	{
		if (Payload.DraggedItems.IsEmpty())
		{
			return ValidateExternalDrop(DropTarget, Payload.SourceOperation);
		}
	
		const FActorTreeItem* DropTargetActor = DropTarget.CastTo<FActorTreeItem>();
		
		// Don't allow dropping items outside the root of the prefab
		if (!DropTargetActor)
		{
			return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::Incompatible, LOCTEXT("MoveOutsidePrefabRoot", "Cannot move entity outside the prefab root"));
		}

		// Lambda so we can manage flow better by early exiting
		auto TryValidateEntityDrop = [this, DropTargetActor, &Payload]() -> TOptional<FSceneOutlinerDragValidationInfo>
		{
			if (UE::SceneGraph::AreEntityProxyActorsEnabled())
			{
				AEntityProxyActor* DropTargetActorProxy = Cast<AEntityProxyActor>(DropTargetActor->Actor);

				if(!ensure(DropTargetActorProxy))
				{
					return TOptional<FSceneOutlinerDragValidationInfo>();
				}

				// Get the actual entity being dropped onto
				verse::entity* DropTargetEntity = DropTargetActorProxy->GetEntity();

				if(!ensure(DropTargetEntity))
				{
					return TOptional<FSceneOutlinerDragValidationInfo>();
				}

				// Get the entities being dragged
				TArray<TWeakObjectPtr<verse::entity>> DraggedEntities;

				TArray<AActor*> DraggedActors = Payload.GetData<AActor*>(SceneOutliner::FActorSelector());
			
				for (AActor* DragActor : DraggedActors)
				{
					AEntityProxyActor* DragActorProxy = Cast<AEntityProxyActor>(DragActor);

					if(!ensure(DragActorProxy))
					{
						continue;
					}
			
					verse::entity* DragEntity = DragActorProxy->GetEntity();

					if(!ensure(DragEntity))
					{
						continue;
					}

					DraggedEntities.Add(DragEntity);
				}

				FText ErrorMsg;

				// Check if the drop is invalid
				if(!UE::SceneGraphEditorUtil::ValidateEntityDrop(DropTargetEntity, DraggedEntities, &ErrorMsg))
				{
					return FSceneOutlinerDragValidationInfo(ESceneOutlinerDropCompatibility::IncompatibleGeneric,
						ErrorMsg);
				}
			}
			
			return TOptional<FSceneOutlinerDragValidationInfo>();
		};

		TOptional<FSceneOutlinerDragValidationInfo> EntityDropValidation = TryValidateEntityDrop();

		if(EntityDropValidation.IsSet())
		{
			return EntityDropValidation.GetValue();
		}

		// If the drop is valid from the entity side of things, we still want to go through the regular actor proxy checks and route for now
		return FActorMode::ValidateDrop(DropTarget, Payload);
	}
	
	void OnExternalDrop(const ISceneOutlinerTreeItem& DropTarget, const FDragDropOperation& Operation) const
	{
		verse::entity* Target = GetTargetEntity(DropTarget);
		if (!Target)
		{
			UE_LOGF(LogEntity, Error, "Drop target is unsupported.");
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("Drop_Transaction", "Drop on Prefab Outliner."));
		FText ErrorText;
		TOptional<UE::Editor::Entity::FDropResult> Result = UE::Editor::Entity::Drop(Target, Operation, &ErrorText);
		if (!Result)
		{
			UE_LOGF(LogEntity, Error, "%ls", *ErrorText.ToString());
			Transaction.Cancel();
			return;
		}

		// Select the result if possible
		if (!Result->Elements.IsEmpty())
		{
			if (TSharedPtr<FEntityPrefabToolkit> Toolkit = EntityPrefabEditorPtr.Pin())
			{
				Toolkit->SelectEntities(Result->Elements);
			}
		}
	}
	
	virtual void OnDrop(ISceneOutlinerTreeItem& DropTarget, const FSceneOutlinerDragDropPayload& Payload, const FSceneOutlinerDragValidationInfo& ValidationInfo) const override
	{
		if (Payload.DraggedItems.IsEmpty())
		{
			if (ValidationInfo.IsValid())
			{
				OnExternalDrop(DropTarget, Payload.SourceOperation);
			}
			return;
		}
		// Detaching entities in the prefab editor would make them leave the scope of the prefab. Instead, we attach them to the root of the prefab.
		if (ValidationInfo.CompatibilityType == ESceneOutlinerDropCompatibility::CompatibleMultipleDetach || ValidationInfo.CompatibilityType == ESceneOutlinerDropCompatibility::CompatibleDetach)
		{
			TArray<TWeakObjectPtr<AActor>> DraggedActors = Payload.GetData<TWeakObjectPtr<AActor>>(SceneOutliner::FWeakActorSelector());
			if (DraggedActors.IsEmpty())
			{
				return;
			}
			
			TSharedPtr<FEntityPrefabToolkit> Toolkit = EntityPrefabEditorPtr.Pin();
			if (!Toolkit)
			{
				return;
			}
			
			verse::entity* RootEntity = Toolkit->GetRootEntity();
			checkf(RootEntity != nullptr, TEXT("Expected root entity of prefab editor to be non-null."));
			
			TArray<TNotNull<verse::entity*>> Entities;
			Entities.Reserve(DraggedActors.Num());
			for (const TWeakObjectPtr<AActor>& Actor : DraggedActors)
			{
				AEntityProxyActor* Proxy = CastChecked<AEntityProxyActor>(Actor.Get());
				verse::entity* Entity = Proxy->GetEntity();
				checkf(Entity != nullptr, TEXT("Expected proxy to have valid entity."));

				if (Entity->GetParentNative() != RootEntity)
				{
					Entities.Add(Entity);
				}
			}

			if (Entities.IsEmpty())
			{
				return;
			}
			
			const FScopedTransaction Transaction(LOCTEXT("UndoAction_AttachEntities", "Attach entities"));
			for (TNotNull<verse::entity*> Entity : Entities)
			{
				UE::SceneGraphAPI::AddEntity(RootEntity, Entity);
			}
			return;
		}
		
		return FActorMode::OnDrop(DropTarget, Payload, ValidationInfo);
	}
	
	/** Returns a context menu widget based on the current selection */
	virtual TSharedPtr<SWidget> CreateContextMenu() override
	{
		UEntityPrefabEditorMenuContext* ContextObject = NewObject<UEntityPrefabEditorMenuContext>();
		ContextObject->Toolkit = EntityPrefabEditorPtr;
		FToolMenuContext ToolMenuContext(EntityPrefabEditorPtr.Pin()->GetToolkitCommands(), TSharedPtr<FExtender>(), ContextObject);

		TSharedPtr<SWidget> MenuWidget = UToolMenus::Get()->GenerateWidget(FEntityPrefabEditorContextMenu::GetContextMenuName(), ToolMenuContext);
		MenuWidget->AddMetadata<FTagMetaData>(MakeShared<FTagMetaData>(FEntityPrefabEditorContextMenu::GetContextMenuName()));
		return MenuWidget;
	}

protected:

	// Called when actors are attached to a parent actor via drag and drop
	virtual void OnActorsAttached(AActor* ParentActor, TArray<TWeakObjectPtr<AActor>> ChildActors) const override
	{
		// When an entity is attached to another entity, it gets some default components so we need to update the details panel to display those
		EntityPrefabEditorPtr.Pin()->OnComponentsEdited();
	}

	virtual TUniquePtr<ISceneOutlinerHierarchy> CreateHierarchy() override
	{
		TUniquePtr<FEntityHierarchy> ActorHierarchy = FEntityHierarchy::Create(this, RepresentingWorld);
		ActorHierarchy->SetShowingComponents(!bHideComponents);
		ActorHierarchy->SetShowingOnlyActorWithValidComponents(!bHideComponents && bHideActorWithNoComponent);
		ActorHierarchy->SetShowingLevelInstances(!bHideLevelInstanceHierarchy);
		ActorHierarchy->SetShowingUnloadedActors(!bHideUnloadedActors);
		ActorHierarchy->SetShowingEmptyFolders(!bHideEmptyFolders);
		ActorHierarchy->SetSearchComponentsByActorName(bSearchComponentsByActorName);

		return ActorHierarchy;
	}
	
private:
	TWeakPtr<FEntityPrefabToolkit> EntityPrefabEditorPtr;
};

//----------------------------------------------------------------------//
// FEntityPrefabFilter
//----------------------------------------------------------------------//
struct FEntityPrefabFilter : public FSceneOutlinerFilter
{
	FEntityPrefabFilter()
		: FSceneOutlinerFilter(EDefaultBehaviour::Fail)
	{}

	virtual bool PassesFilter(const ISceneOutlinerTreeItem& InItem) const override
	{
		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			if (const FActorTreeItem* ActorItem = InItem.CastTo<FActorTreeItem>())
			{
				return ActorItem->IsValid() && Cast<AEntityProxyActor>(ActorItem->Actor.Get());
			}
			else if (const FComponentTreeItem* ComponentItem = InItem.CastTo<FComponentTreeItem>())
			{
				return ComponentItem->IsValid() && Cast<UEntityProxyActorComponent>(ComponentItem->Component.Get());
			}
		}

		return DefaultBehaviour == EDefaultBehaviour::Pass;
	}

	virtual bool GetInteractiveState(const ISceneOutlinerTreeItem& InItem) const override
	{
		if (const FActorTreeItem* ActorItem = InItem.CastTo<FActorTreeItem>())
		{
			return ActorItem->IsValid() && !ActorItem->Actor.Get()->HasAnyFlags(RF_ClassDefaultObject);
		}
		return DefaultBehaviour == EDefaultBehaviour::Pass;
	}
};

//----------------------------------------------------------------------//
// FEntityPrefabToolkit
//----------------------------------------------------------------------//
FEntityPrefabToolkit::FEntityPrefabToolkit(UAssetEditor* InOwningAssetEditor)
	: FBaseAssetToolkit(InOwningAssetEditor)
	, SelectionSetName(FString::Printf(TEXT("EntityPrefabEditor%p"), this))
{
	FPreviewScene::ConstructionValues PreviewSceneArgs;
	PreviewSceneArgs.AllowLumenPrimitiveTrackingInPreviewWorld(true);
	AdvancedPreviewScene = MakeShared<FAdvancedPreviewScene>(PreviewSceneArgs);

	// Apply small Z offset to not hide the grid
	constexpr float DefaultFloorOffset = 1.0f;
	AdvancedPreviewScene->SetFloorOffset(DefaultFloorOffset);

	DataStorage = UE::Editor::DataStorage::GetMutableDataStorageFeature<UE::Editor::DataStorage::ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);

	// Create scope row for Editor Scope Tree, parented to the current context
	if (DataStorage)
	{
		using namespace UE::Editor::DataStorage::Scope;
		PrefabEditorScopeRow = DataStorage->AddScopeRow(TEXT("Prefab Editor"));
		DataStorage->SetParentScope(PrefabEditorScopeRow, GetCurrentScope());
	}

	// Setup our default layout
	StandaloneDefaultLayout = FTabManager::NewLayout(FName("EntityPrefabEditorLayout_v1"))
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.7f)
					->AddTab(FBaseAssetToolkit::ViewportTabID, ETabState::OpenedTab)
					->SetHideTabWell(true)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.3f)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.4f)
						->AddTab(OutlinerTabID, ETabState::OpenedTab)
						->AddTab(ClassSettingsTabID, ETabState::OpenedTab)
						->SetForegroundTab(OutlinerTabID)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.6f)
						->AddTab(DetailsTabID, ETabState::OpenedTab)
						->SetForegroundTab(DetailsTabID)
					)
				)
			)
		);
}

FEntityPrefabToolkit::~FEntityPrefabToolkit()
{
	// Clean up the scope rows. OnTabClosed isn't guaranteed to fire when the whole editor closes, so
	// make sure the details panel scope is removed here
	if (DataStorage)
	{
		if (DataStorage->IsRowAvailable(DetailsPanelScopeRow))
		{
			DataStorage->RemoveScopeRow(DetailsPanelScopeRow);
			DetailsPanelScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
		}
		if (DataStorage->IsRowAvailable(PrefabEditorScopeRow))
		{
			DataStorage->RemoveScopeRow(PrefabEditorScopeRow);
			PrefabEditorScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
		}
	}

	if (OnPackageSavedHandle.IsValid())
	{
		UPackage::PackageSavedWithContextEvent.Remove(OnPackageSavedHandle);
	}

	if (EntityPrefabToolkitLocals::CVarDisconnectLevelEditorHooksInPrefabEditor->GetBool() == false)
	{
		if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
		{
			LevelEditor->OnComponentsEdited().RemoveAll(this);
		}
	}
	if (OnActorSpawnedHandle.IsValid() && AdvancedPreviewScene && AdvancedPreviewScene->GetWorld())
	{
		AdvancedPreviewScene->GetWorld()->RemoveOnActorSpawnedHandler(OnActorSpawnedHandle);
		AdvancedPreviewScene->GetWorld()->RemoveOnActorDestroyedHandler(OnActorDestroyedHandle);
	}
	
	UE::SceneGraph::OnEntityProxyActorsToggled().RemoveAll(this);

	ClearSelection(); // Make sure we deselect all entities belonging to us in TEDS
	EditorModeManager->GetEditorSelectionSet()->OnChanged().RemoveAll(this);
	EditorModeManager->GetEditorSelectionSet()->OnPreChange().RemoveAll(this);

	// Remove our gizmo toggle handles
	EntityPrefabToolkitLocals::CVarUseITFViewportInteractions->OnChangedDelegate().RemoveAll(this);

	ShutdownQueries();

	// Explicit teardown for the preview-world LevelEntity and SimulationEntity
	// actor rows so subsequent prefab opens do not relink to stale rows. 
	if (UE::EntityEditor::VerseFields::IsEnabled()
		&& AdvancedPreviewScene && AdvancedPreviewScene->GetWorld())
	{
		using namespace UE::Editor::DataStorage;
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage)
		{
			if (ICompatibilityProvider* Compat = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
			{
				UWorld* PreviewWorld = AdvancedPreviewScene->GetWorld();

				// Look up the VerseFieldOf relation handle once.
				// Field row = Subject, parent entity row = Object.
				const RelationTypeHandle VerseFieldOfHandle =
					Storage->FindRelationType(UE::EntityEditor::VerseFields::VerseFieldOfRelationName);

				// Helper: destroy all Field rows owned by a given entity row, then
				// remove the entity's own compat row.
				auto DestroyFieldsAndRemoveEntity = [&](RowHandle EntityRow, auto* EntityActor)
				{
					if (VerseFieldOfHandle != InvalidRelationTypeHandle
						&& Storage->IsRowAssigned(EntityRow))
					{
						// Collect Field rows first to avoid mutating the relation
						// while iterating it.
						TArray<RowHandle, TInlineAllocator<8>> FieldRows;
						Storage->ForEachRelationSubject(VerseFieldOfHandle, EntityRow,
							[&FieldRows](RowHandle FieldRow)
							{
								FieldRows.Add(FieldRow);
							});
						for (RowHandle FieldRow : FieldRows) //-V1078
						{
							Storage->RemoveRow(FieldRow);
						}
					}
					Compat->RemoveCompatibleObjectExplicit(EntityActor);
				};

				if (ULevel* PersistentLevel = PreviewWorld->PersistentLevel)
				{
					if (ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(PersistentLevel))
					{
						const RowHandle EntityRow = Compat->FindRowWithCompatibleObject(LevelEntityActor);
						DestroyFieldsAndRemoveEntity(EntityRow, LevelEntityActor);
					}
				}
				if (ASimulationEntity* SimEntityActor = ASimulationEntity::GetSimulationEntityActor(PreviewWorld))
				{
					const RowHandle EntityRow = Compat->FindRowWithCompatibleObject(SimEntityActor);
					DestroyFieldsAndRemoveEntity(EntityRow, SimEntityActor);
				}
			}
		}
	}
}

void FEntityPrefabToolkit::SelectEntity(const verse::entity* Entity, ESelectionType SelectionType)
{
	FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
	SelectEntities(Handle.IsSet() ? MakeArrayView(&Handle, 1) : TArrayView<FTypedElementHandle>(), SelectionType);
}

void FEntityPrefabToolkit::SelectEntities(TArrayView<FTypedElementHandle> EntityHandles, ESelectionType SelectionType)
{
	if (UTypedElementSelectionSet* SelectionSet = GetEditorModeManager().GetEditorSelectionSet())
	{
		FTypedElementSelectionOptions Options;
		Options.SetNameForTEDSIntegration(GetTEDSSelectionSetName());

		if (EntityHandles.IsEmpty())
		{
			SelectionSet->ClearSelection(Options);
			return;
		}

		if (EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool())
		{
			switch (SelectionType)
			{
			case ESelectionType::Append:
				SelectionSet->SelectElements(EntityHandles, Options);
				break;
			case ESelectionType::Replace:
				SelectionSet->SetSelection(EntityHandles, Options);
				break;
			case ESelectionType::Toggle:
				{
					TArray<FTypedElementHandle> SelectHandles;
					TArray<FTypedElementHandle> DeselectHandles;
					
					FTypedElementIsSelectedOptions IsSelectedOptions;
					IsSelectedOptions.SetNameForTEDSIntegration(GetTEDSSelectionSetName());
					for (const FTypedElementHandle& Handle : EntityHandles)
					{
						if (Handle)
						{
							if (SelectionSet->IsElementSelected(Handle, IsSelectedOptions))
							{
								DeselectHandles.Add(Handle);
							}
							else
							{
								SelectHandles.Add(Handle);
							}
						}
					}

					SelectionSet->DeselectElements(DeselectHandles, Options);
					SelectionSet->SelectElements(SelectHandles, Options);
				}
				break;
			default:
				checkf(false, TEXT("Invalid input."));
				break;
			}
		}
		else
		{
			switch (SelectionType)
			{
			case ESelectionType::Append:
			case ESelectionType::Replace:
				SelectionSet->SetSelection(EntityHandles.Left(1), Options);
				break;
			case ESelectionType::Toggle:
				{
					FTypedElementIsSelectedOptions IsSelectedOptions;
					IsSelectedOptions.SetNameForTEDSIntegration(GetTEDSSelectionSetName());
					FTypedElementHandle* SelectHandle = EntityHandles.FindByPredicate([SelectionSet, &IsSelectedOptions](const FTypedElementHandle& Handle)
						{
							return Handle && !SelectionSet->IsElementSelected(Handle, IsSelectedOptions);
						});

					if (SelectHandle)
					{
						SelectionSet->SetSelection(MakeArrayView(SelectHandle, 1), Options);
					}
					else
					{
						SelectionSet->ClearSelection(Options);
					}
				}
				break;
			default:
				checkf(false, TEXT("Invalid input."));
				break;
			}
		}
	}
}


void FEntityPrefabToolkit::ClearSelection()
{
	// We are simply going to clear the TEv1 selection set, which should handle removing the selection column from TEDS
	UTypedElementSelectionSet* SelectionSet = GetEditorModeManager().GetEditorSelectionSet();
	SelectionSet->ClearSelection(FTypedElementSelectionOptions());

	bSelectionDirty = true;
}

void FEntityPrefabToolkit::OnEntityProxyActorsToggled()
{
	ClearSelection();
}

TArray<TWeakObjectPtr<verse::entity>> FEntityPrefabToolkit::QuerySelectedEntities() const
{
	using namespace UE::Editor::DataStorage;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::QuerySelectedEntities");
	TArray<TWeakObjectPtr<verse::entity>> Selection;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS([&Selection](TNotNull<verse::entity*> Entity)
		{
			Selection.Add(Entity);
        	
		}, GetTEDSSelectionSetName());
	}
	else
	{
		if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			return Selection;
		}
		
		TArray<AEntityProxyActor*> SelectedEntities = EditorModeManager->GetEditorSelectionSet()->GetSelectedObjects<AEntityProxyActor>();

		for(AEntityProxyActor* ActorProxy : SelectedEntities)
		{
			Selection.Add(ActorProxy->GetEntity());
		}
	}
	
	return Selection;
}

static verse::entity* GetSharedParentEntity(verse::entity* Left, verse::entity* Right)
{
	if (IsValid(Left) == false || IsValid(Right) == false)
	{
		return nullptr;
	}

	verse::entity* LeftParent = Left;
	while (IsValid(LeftParent))
	{
		verse::entity* RightParent = Right;
		while (IsValid(RightParent))
		{
			if (LeftParent == RightParent)
			{
				return LeftParent;
			}

			RightParent = RightParent->GetParentNative();
		}

		LeftParent = LeftParent->GetParentNative();
	}

	// Should never get here
	return nullptr;
}

TArray<TWeakObjectPtr<verse::component>> FEntityPrefabToolkit::QuerySelectedComponents() const
{
	using namespace UE::Editor::DataStorage;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::QuerySelectedComponents");
	TArray<TWeakObjectPtr<verse::component>> Selection;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedComponentInTEDS([&Selection](TNotNull<verse::component*> Component)
		{
			Selection.Add(Component);

		}, GetTEDSSelectionSetName());
	}

	return Selection;
}

#if WITH_AUTOMATION_WORKER
TArray<TWeakObjectPtr<verse::component>> FEntityPrefabToolkit::QueryComponentsOnSelectedEntity() const
{
	using namespace UE::Editor::DataStorage;

	TArray<TWeakObjectPtr<verse::component>> Result;

	if (!SubobjectEditor)
	{
		return Result;
	}

	const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!CoreProvider)
	{
		return Result;
	}

	TFunction<void(const FSubobjectEditorTreeNodePtrType&)> WalkNode = [&](const FSubobjectEditorTreeNodePtrType& Node)
	{
		for (const FSubobjectEditorTreeNodePtrType& Child : Node->GetChildren())
		{
			WalkNode(Child);
		}

		const FSubobjectData* NodeData = Node ? Node->GetDataSource() : nullptr;
		if (!NodeData)
		{
			return;
		}

		const auto* TedsRow = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
		if (!TedsRow || !UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(*CoreProvider, *TedsRow))
		{
			return;
		}

		for (RowHandle Row : UE::SceneGraphEditorUtil::GetRepresentedItems(*CoreProvider, *TedsRow))
		{
			const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
			if (UObjectColumn)
			{
				if (verse::component* Comp = Cast<verse::component>(UObjectColumn->Object.Get()))
				{
					Result.Add(Comp);
				}
			}
		}
	};

	for (const FSubobjectEditorTreeNodePtrType& Root : SubobjectEditor->GetRootNodes())
	{
		WalkNode(Root);
	}

	return Result;
}
#endif // WITH_AUTOMATION_WORKER

TArray<UE::Editor::DataStorage::RowHandle> FEntityPrefabToolkit::QuerySelectedRemovedComponents() const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Rows;
	if (!HierarchyViewer || !DataStorage)
	{
		return Rows;
	}

	HierarchyViewer->ForEachSelectedRow([this, &Rows](RowHandle Row)
	{
		if (DataStorage->HasColumns<FPrefabRemovedComponentColumn>(Row))
		{
			Rows.Add(Row);
		}
	});

	return Rows;
}

TArray<UE::Editor::DataStorage::RowHandle> FEntityPrefabToolkit::QuerySelectedRemovedEntities() const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Rows;
	if (!HierarchyViewer || !DataStorage)
	{
		return Rows;
	}

	HierarchyViewer->ForEachSelectedRow([this, &Rows](RowHandle Row)
	{
		if (DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row))
		{
			Rows.Add(Row);
		}
	});

	return Rows;
}

TArray<UEntityPrefab*> FEntityPrefabToolkit::QuerySelectedPrefabAssets() const
{
	TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	TArray<UEntityPrefab*> SelectedPrefabAssets;

	for (const TWeakObjectPtr<verse::entity>& EntityPtr : SelectedEntities)
	{
		const verse::entity* Entity = EntityPtr.Get();
		if (!Entity)
		{
			continue;
		}

		if (UE::SceneGraphUtil::IsPrefabInstanceRoot(Entity) || UE::SceneGraphUtil::IsPrefabInstanceRootNested(Entity))
		{
			if (UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(Entity, /*bSearchNested=*/ true))
			{
				SelectedPrefabAssets.AddUnique(Prefab);
			}
		}
	}

	return SelectedPrefabAssets;
}

void FEntityPrefabToolkit::DeleteSelectedEntities()
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	using namespace EntityPrefabToolkitLocals;

	TArray<TNotNull<verse::entity*>> EntitiesToDelete = UnwrapWeakPointers(QuerySelectedEntities());
	if (EntitiesToDelete.IsEmpty())
	{
		return;
	}

	verse::entity* SharedParentEntity = EntitiesToDelete[0]->GetParentNative();
	for (int32 Idx = 1; Idx < EntitiesToDelete.Num(); ++Idx)
	{
		SharedParentEntity = GetSharedParentEntity(SharedParentEntity, EntitiesToDelete[Idx]->GetParentNative());
	}

	const FScopedTransaction Transaction(LOCTEXT("DeleteEntity", "Delete Entity"));

	UE::SceneGraphEditorUtil::FDeleteEntitiesActionOptions DeletionOptions;

	// This only matters if we're not using TEDS. If we are, this selection set is empty, and nothing happens
	DeletionOptions.SelectionSetToRemoveFrom = EditorModeManager->GetEditorSelectionSet();

	UE::SceneGraphEditorUtil::DeleteEntities_UIAction(EntitiesToDelete, DeletionOptions);

	SelectEntity(SharedParentEntity);
}

bool FEntityPrefabToolkit::CanDeleteSelectedEntities() const
{
	return !SelectionContainsRootEntity();

}

bool FEntityPrefabToolkit::CanCopySelectedEntities() const
{
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	for (TWeakObjectPtr<verse::entity> EntityPtr : SelectedEntities)
	{
		verse::entity* Entity = EntityPtr.Get();
		if (!IsValid(Entity) || !UE::SceneGraphUtil::CanExportEntity(Entity) || IsRootEntity(Entity))
		{
			return false;
		}
	}

	return true;
}

void FEntityPrefabToolkit::CopySelectedEntities()
{
	auto PinnedToolkitHost = ToolkitHost.Pin();
	if (!PinnedToolkitHost)
	{
		return;
	}

	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	UTypedElementCommonActions* CommonActions = ToolkitHost.Pin()->GetCommonActions();
	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		// Disable the function if any of these are AEntityProxyActor
		bool bHasActorProxy = false;
		SelectionSet->ForEachSelectedElementHandle([&bHasActorProxy](const FTypedElementHandle& Handle)
			{
				if (Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(Handle, /*bSilent*/ true)))
				{
					bHasActorProxy = true;
					return false;
				}
				return true;
			});
		if (bHasActorProxy)
		{
			return;
		}
	}
	else
	{
		SelectionSet->ForEachSelectedElementHandle([](const FTypedElementHandle& Handle)
			{
				if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(Handle, true)))
				{
					Proxy->PrepareEntityDuplication();
				}
			
				return true;
			});
	}
	CommonActions->CopySelectedElements(SelectionSet);
}

bool FEntityPrefabToolkit::CanCutSelectedEntities() const
{
	return CanCopySelectedEntities() && CanDeleteSelectedEntities();
}

void FEntityPrefabToolkit::CutSelectedEntities()
{
	CopySelectedEntities();
	DeleteSelectedEntities();
}

bool FEntityPrefabToolkit::CanPasteCopiedEntities()
{
	// We are simply mirroring what UEditorEngine::CanPasteSelectedActorsFromClipboard does to check if paste is valid, but we could probably use a more
	// robust system in the future once we handle copying entities directly
	FString PasteString;
	FPlatformApplicationMisc::ClipboardPaste(PasteString);
	return PasteString.StartsWith( "Begin ElementGroup" );

}

void FEntityPrefabToolkit::PasteSelectedEntities()
{
	const FScopedTransaction Transaction(LOCTEXT("PasteEntities", "Paste Entities"));
	
	UTypedElementSelectionSet* SelectionSet = EditorModeManager->GetEditorSelectionSet();
	
	TArray<FTypedElementHandle> PastedHandles;
	TSharedPtr<IToolkitHost> PinnedToolkitHost = ToolkitHost.Pin();
	if (!PinnedToolkitHost)
	{
		return;
	}

	UTypedElementCommonActions* CommonActions = PinnedToolkitHost->GetCommonActions();
	FTypedElementPasteOptions Options;
	
	Options.PasteUnder = UE::EntityTypedElementSupport::AcquireTypedElementHandle(RootEntity.Get(), true);
	PastedHandles = CommonActions->PasteElements(SelectionSet, AdvancedPreviewScene->GetWorld(), Options);
	
	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
		for (const FTypedElementHandle& ElementHandle : PastedHandles)
		{
			TTypedElement<ITypedElementObjectInterface> ObjectInterface = Registry->GetElement<ITypedElementObjectInterface>(ElementHandle);
			if (ObjectInterface)
			{
				/*
				 * We need to call PostDuplicate on proxy actors so the actual underlying entity is properly duplicated after the paste
				 * Note: We cast to AEntityProxyActor but store as AActor on purpose, because we want to make sure this is only run on entities,
				 * but AEntityProxyActor::PostDuplicate is protected, so we call the Actor version
				 */
				if (AActor* PastedActor = ObjectInterface.GetObjectAs<AEntityProxyActor>())
				{
					PastedActor->PostDuplicate(EDuplicateMode::Normal);
				}
			}
		}
	}
	
	SelectionSet->SetSelection(PastedHandles, FTypedElementSelectionOptions().SetNameForTEDSIntegration(SelectionSetName));
}

void FEntityPrefabToolkit::DuplicateSelectedEntities()
{
	const FScopedTransaction Transaction(LOCTEXT("DuplicateEntities", "Duplicate Entities"));

	TArray<TWeakObjectPtr<verse::entity>> EntitiesToDuplicate = QuerySelectedEntities();
	TArray<FTypedElementHandle> DuplicatedElementHandles;

	TMap<const verse::entity*, TMap<FString, TSet<int32>>> LocalDuplicateSuffixesMap;

	for (TWeakObjectPtr<verse::entity>& EntityWeak : EntitiesToDuplicate)
	{
		if(EntityWeak.Get())
		{
			FName DuplicateNameOverride = UE::EntityNameHelpers::GetEntityNameWithoutGuid(EntityWeak.Get()->GetFName());
			DuplicateNameOverride = UE::EntityNameHelpers::MakeIncrementedEntityName(EntityWeak.Get()->GetParentNative(), DuplicateNameOverride.ToString(), &LocalDuplicateSuffixesMap);

			TNotNull<verse::entity*> Entity = UE::SceneGraphUtil::DuplicateEntity(EntityWeak.Get(), DuplicateNameOverride);
			DuplicatedElementHandles.Add(UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true));
		}
	}

	// Select the newly duplicated entities
	GetEditorModeManager().GetEditorSelectionSet()->SetSelection(
		DuplicatedElementHandles, 
		FTypedElementSelectionOptions().SetNameForTEDSIntegration(GetTEDSSelectionSetName()));
}

bool FEntityPrefabToolkit::CanRenameSelectedEntities() const
{
	// Cannot rename the root entity as it just reverts on saving anyways.
	// We can also only rename if a single item is selected and the entity does not belong to a nested prefab.
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
	return EntityPrefabToolkitLocals::HaveSingleElementSelection(SelectedEntities)
		&& !SelectionContainsRootEntity()
		&& UE::SceneGraphUtil::CanRenameEntity(SelectedEntities[0].Get());
}

void FEntityPrefabToolkit::RenameSelectedEntities()
{
	using namespace UE::Editor::DataStorage;
	
	// The selection is already synced to our selection so we simply execute a rename there
	if (EntityPrefabToolkitLocals::UseTedsHierarchyViewer())
	{
		if (FTableViewerRenameSelectionColumn* RenameEventColumn
			= DataStorage->GetColumn<FTableViewerRenameSelectionColumn>(HierarchyViewer->GetWidgetRowHandle()))
		{
			if (RenameEventColumn->OnRenameSelection)
			{
				RenameEventColumn->OnRenameSelection->Broadcast();
			}
		}
	}
	else
	{
		SceneOutliner->Rename_Execute();
	}
}

namespace EntityPrefabToolkitLocals
{
// Drop handler for the TEDS hierarchy viewer that makes the prefab's editing verse scope live while a drop is evaluated/applied
class FEntityPrefabHierarchyDropHandler : public UE::Editor::FWidgetDropHandler
{
public:
	FEntityPrefabHierarchyDropHandler(TWeakPtr<UE::Editor::DataStorage::ITableViewer> InTableViewer,
		TWeakObjectPtr<UTypedElementSelectionSet> InSelectionSet, UE::Editor::DataStorage::RowHandle InScopeRow)
		: FWidgetDropHandler(InSelectionSet)
		, Inner(MakeUnique<UE::Editor::DataStorage::Widgets::FTableViewerWidgetDropHandler>(MoveTemp(InTableViewer), InSelectionSet))
		, ScopeRow(InScopeRow)
	{
	}

	virtual bool OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDragEnter(Geometry, InputEvent);
	}

	virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDragOver(Geometry, InputEvent);
	}

	virtual bool OnDragLeave(const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDragLeave(InputEvent);
	}

	virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override
	{
		UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
		return Inner->OnDrop(Geometry, InputEvent);
	}

private:
	TUniquePtr<UE::Editor::DataStorage::Widgets::FTableViewerWidgetDropHandler> Inner;
	UE::Editor::DataStorage::RowHandle ScopeRow;
};
} // namespace EntityPrefabToolkitLocals

void FEntityPrefabToolkit::CreateHierarchyViewer()
{
	using namespace UE::Editor::DataStorage::Queries;

	TSharedRef<QueryStack::FQueryNode> QueryNode =
		MakeShared<QueryStack::FQueryNode>(*DataStorage, 
		Select()
		.Where()
			.Any<FEntityTag, FEntityComponentTag, FPrefabRemovedEntityTag, FPrefabRemovedComponentColumn>()
			.None<FHideRowFromUITag>()
		.Compile());

	// A hierarchy change (e.g drag n drop) currently causes a topology change because of the addition of the hierarchy change tag, so 
	// refresh on update picks up that and correctly refreshes the UI. We might need to revisit if that changes with TEDS Relations in the future.
	TSharedRef<QueryStack::FRowQueryResultsNode> QueryResultsNode =
		MakeShared<QueryStack::FRowQueryResultsNode>(*DataStorage,
			QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

	// Then we add a node to filter out entities/components that don't belong to our world
	PrefabEditorWorldNode =
		MakeShared<EntityPrefabToolkitLocals::FPrefabEditorWorldNode>(DataStorage, QueryResultsNode, AdvancedPreviewScene->GetWorld());

	// Using the Teds Outliner Purpose for matching customization for now
	IUiProvider::FPurposeID CellPurposeId = IUiProvider::FPurposeInfo("PrefabEditor", "Outliner", NAME_None).GeneratePurposeID();
	IUiProvider::FPurposeID HeaderPurposeId = IUiProvider::FPurposeInfo("PrefabEditor", "Header", NAME_None).GeneratePurposeID();

	TSharedPtr<IHierarchyViewerDataInterface> HierarchyData = MakeShared<FHierarchyViewerData>(*DataStorage, DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName));

	// General queries used for basic filters, add here so they are only added once and their lifetime 
	// can be managed by the prefab editor (since SetupQueries runs PostInit)
	PrefabColumnQueryHandle = DataStorage->RegisterQuery(
	Select()
		.Where(TColumn<FPrefabColumn>())
	.Compile());

	AlertColumnsQueryHandle = DataStorage->RegisterQuery(
	Select()
		.Where(TColumn<FTedsAlertColumn>() || TColumn<FTedsChildAlertColumn>())
	.Compile());
	
	TArray<TSharedPtr<FTedsFilter>> Filters;
	CreateFilters(Filters);
	TArray<TSharedPtr<FTedsCompositeHierarchyViewerOption>> Options;
	// Adds a "Show" toggle that reads/writes a boolean field on UEntityPrefabEditorSettings and applies the value to the filter node.
	auto AddShowToggle = [&Options](FText Label, FText Tooltip, bool UEntityPrefabEditorSettings::* SettingField, TFunction<void(bool)> ApplyToFilter) -> void
	{
		const bool bInitialIsVisible = GetDefault<UEntityPrefabEditorSettings>()->*SettingField;

		TSharedPtr<FTedsCompositeHierarchyViewerOption> Option = MakeShared<FTedsCompositeHierarchyViewerOption>(
			MoveTemp(Label),
			MoveTemp(Tooltip),
			FTedsCompositeHierarchyViewerOption::EOptionCategories::Show,
			bInitialIsVisible);

		ApplyToFilter(bInitialIsVisible);

		Option->OnToggle().AddLambda([SettingField, ApplyToFilter = MoveTemp(ApplyToFilter)](bool bShow)
		{
			if (UEntityPrefabEditorSettings* const Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
			{
				Settings->*SettingField = bShow;
				Settings->SaveConfig();
			}
			ApplyToFilter(bShow);
		});

		Options.Add(MoveTemp(Option));
	};

	AddShowToggle(
		LOCTEXT("ShowComponents", "Show Components"),
		LOCTEXT("ShowComponentsToolTip", "Show components in the TEDS outliner"),
		&UEntityPrefabEditorSettings::bShowComponentsInOutliner,
		[this](bool)
		{
			PrefabEditorWorldNode->RefreshVisibility();
		});

	AddShowToggle(
		LOCTEXT("ShowRemovedEntities", "Show Removed Entities"),
		LOCTEXT("ShowRemovedEntitiesToolTip", "Show ghost rows for entities removed from this prefab instance."),
		&UEntityPrefabEditorSettings::bShowRemovedEntitiesInOutliner,
		[this](bool)
		{
			PrefabEditorWorldNode->RefreshVisibility();
		});

	AddShowToggle(
		LOCTEXT("ShowRemovedComponents", "Show Removed Components"),
		LOCTEXT("ShowRemovedComponentsToolTip", "Show ghost rows for components removed from this prefab instance."),
		&UEntityPrefabEditorSettings::bShowRemovedComponentsInOutliner,
		[this](bool)
		{
			PrefabEditorWorldNode->RefreshVisibility();
		});

	const bool bInitialShowParentRowsWhenFiltered = GetDefault<UEntityPrefabEditorSettings>()->bShowParentRowsWhenFiltered;
	{
		TSharedPtr<FTedsCompositeHierarchyViewerOption> ShowParentRowsWhenFilteredOption = MakeShared<FTedsCompositeHierarchyViewerOption>(
			LOCTEXT("ShowParentRowsWhenFiltered", "Show Parent Rows When Filtered"),
			LOCTEXT("ShowParentRowsWhenFilteredToolTip", "Show the parent hierarchy of rows even if they were searched or filtered out."),
			FTedsCompositeHierarchyViewerOption::EOptionCategories::Hierarchy,
			bInitialShowParentRowsWhenFiltered);
		
		ShowParentRowsWhenFilteredOption->OnToggle().AddSP(this, &FEntityPrefabToolkit::OnToggleShowFilteredParentHierarchy);

		Options.Add(ShowParentRowsWhenFilteredOption);
	}
	
	const bool bInitialExpandNewRows = GetDefault<UEntityPrefabEditorSettings>()->bExpandNewRows;
    {
    	TSharedPtr<FTedsCompositeHierarchyViewerOption> ExpandNewRowsOption = MakeShared<FTedsCompositeHierarchyViewerOption>(
    		LOCTEXT("ExpandNewRows", "Expand New Rows"),
    		LOCTEXT("ExpandNewRowsToolTip", "Expand any new rows that come into view."),
    		FTedsCompositeHierarchyViewerOption::EOptionCategories::Hierarchy,
    		bInitialExpandNewRows);
    	
    	ExpandNewRowsOption->OnToggle().AddSP(this, &FEntityPrefabToolkit::OnToggleExpandNewRows);

    	Options.Add(ExpandNewRowsOption);
    }

	TArray<TWeakObjectPtr<const UScriptStruct>> ColumnDescription = {
		FVisibleInEditorColumn::StaticStruct(),
		FTedsPrimaryPackageObjectTag::StaticStruct(),
		FTypedElementLabelColumn::StaticStruct(),
		FTypedElementClassTypeInfoColumn::StaticStruct(),
		FPrefabColumn::StaticStruct(),
		FTedsAlertColumn::StaticStruct(),
		FTedsChildAlertColumn::StaticStruct(),
		FTypedElementPackageReference::StaticStruct()
	};

	if (EntityPrefabToolkitLocals::UseFavoriteWidgets())
	{
		ColumnDescription.Add(FFavoriteTag::StaticStruct());
	}

	HierarchyViewer = SNew(STedsCompositeHierarchyViewer, HierarchyData)
		.Filters(Filters)
		.CommonSectionFilters({"Prefab", "AlertFilter", "light_component", "mesh_component", "particle_system_component", "sound_component"})
		.ShowFilteredParentHierarchy(bInitialShowParentRowsWhenFiltered)
		.Options(MoveTemp(Options))
		.StatusBarText(TAttribute<FText>::CreateSP(this, &FEntityPrefabToolkit::GetOutlinerStatusBarText))
		.OnModelChanged(this, &FEntityPrefabToolkit::OnModelChanged)
		.HierarchyViewerArgs(SHierarchyViewer::FArguments()
			.AllNodeProvider(PrefabEditorWorldNode)
			.TableViewerIdentifier(OutlinerTabID) // This will change to be the Prefab's ID post init
			.Columns(ColumnDescription)
			.PrimaryColumn(FTypedElementLabelColumn::StaticStruct()) // The expander arrow should show up on the label column
			// Label column is editable but CanRenameEntity rules are applied inside FOutlinerEntityTextWidgetConstructor 
			.ColumnMetaData({MakeShared<FColumnMetaData>(FTypedElementLabelColumn::StaticStruct(), FColumnMetaData::EFlags::IsMutable)})
			.CellWidgetPurpose(CellPurposeId)
			.HeaderWidgetPurpose(HeaderPurposeId)
			.OnSelectionChanged(SHierarchyViewer::FOnSelectionChanged::CreateSP(this, &FEntityPrefabToolkit::OnHierarchyViewerSelectionChanged))
			.PersistUIRowsOnClose(EntityPrefabToolkitLocals::PersistTedsUIRowsInPrefabEditor())
			.GetCustomTableViewerRowMapping(TableViewerUtils::FGetTableViewerRowMapping::CreateSP(this, &FEntityPrefabToolkit::GetHierarchyViewerCustomMapping))
			.ExpandNewRows(bInitialExpandNewRows)
			.ListSelectionMode(EntityPrefabToolkitLocals::CVarUseMultiSelectInEntityPrefabEditor->GetBool() ? ESelectionMode::Multi : ESelectionMode::Single)
			.AllowInvisibleItemSelection(true)
			.AllowDragToScroll(true)
			.ShowWires(true));

	HierarchyViewer->SetDropHandler(MakeUnique<EntityPrefabToolkitLocals::FEntityPrefabHierarchyDropHandler>(HierarchyViewer, GetEditorModeManager().GetEditorSelectionSet(), PrefabEditorScopeRow));

	// Bind widget row columns for UI actions like context menus and double clicks
	const RowHandle WidgetRow = HierarchyViewer->GetWidgetRowHandle();

	DataStorage->AddColumn<FTableViewerRenameSelectionColumn>(WidgetRow);

	TWeakPtr<FEntityPrefabToolkit> EntityPrefabEditorPtr = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared());
	
	if (FWidgetContextMenuColumn* ContextMenuColumn = DataStorage->GetColumn<FWidgetContextMenuColumn>(WidgetRow))
	{
		ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
		ContextMenuColumn->OnContextMenuOpening->BindLambda([EntityPrefabEditorPtr]() -> TSharedPtr<SWidget>
		{
			if (TSharedPtr<FEntityPrefabToolkit> EntityPrefabEditorPin = EntityPrefabEditorPtr.Pin())
			{
				UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(EntityPrefabEditorPin->PrefabEditorScopeRow);

				UEntityPrefabEditorMenuContext* ContextObject = NewObject<UEntityPrefabEditorMenuContext>();
	            ContextObject->Toolkit = EntityPrefabEditorPtr;
	            FToolMenuContext ToolMenuContext(EntityPrefabEditorPin->GetToolkitCommands(), TSharedPtr<FExtender>(), ContextObject);
	    
	            TSharedPtr<SWidget> MenuWidget = UToolMenus::Get()->GenerateWidget(FEntityPrefabEditorContextMenu::GetContextMenuName(), ToolMenuContext);
	            MenuWidget->AddMetadata<FTagMetaData>(MakeShared<FTagMetaData>(FEntityPrefabEditorContextMenu::GetContextMenuName()));
	            return MenuWidget;
			}
			return SNullWidget::NullWidget;
		});
	}
	if (FWidgetDoubleClickedColumn* DoubleClickedColumn = DataStorage->GetColumn<FWidgetDoubleClickedColumn>(WidgetRow))
	{
		DoubleClickedColumn->OnMouseButtonDoubleClick = MakeShared<FWidgetDoubleClickedColumn::FOnMouseButtonDoubleClick>();
		DoubleClickedColumn->OnMouseButtonDoubleClick->BindLambda([EntityPrefabEditorPtr](FTedsRowHandle Row)
		{
			if (TSharedPtr<FEntityPrefabToolkit> EntityPrefabEditorPin = EntityPrefabEditorPtr.Pin())
			{
				// It is safe to assume that the item we are double clicking on is selected
				EntityPrefabEditorPin->FocusOnSelection();
			}
		});
	}
}

bool FEntityPrefabToolkit::IsComponentSelectionValid() const
{
	return bComponentSelectionValid;
}

void FEntityPrefabToolkit::OnHierarchyViewerSelectionChanged(UE::Editor::DataStorage::RowHandle, ESelectInfo::Type SelectInfo)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	auto SearchEditorTree = [](auto&& Self, const FSubobjectEditorTreeNodePtrType& Node, TFunctionRef<void(FSubobjectEditorTreeNodePtrType Ptr)> Ftor) -> void
	{
		for (const FSubobjectEditorTreeNodePtrType& Child : Node->GetChildren())
		{
			Self(Self, Child, Ftor);
		}
		Ftor(Node);
	};

	auto GetComponentDataStorageRowHandles = [this](UE::Editor::DataStorage::RowHandle RowHandle, const verse::component* Component) -> TArray<UE::Editor::DataStorage::RowHandle>
	{
		TArray<UE::Editor::DataStorage::RowHandle> FoundRows;

		if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = DataStorage->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(RowHandle))
		{
			for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
			{
				const FTypedElementUObjectColumn* UObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row);

				if (UObjectColumn && DataStorage->HasColumns<FEntityComponentTag>(Row))
				{
					if (Component == Cast<verse::component>(UObjectColumn->Object.Get()))
					{
						FoundRows.Add(Row);
					}
				}
			}
		}

		return FoundRows;
	};

	auto SelectComponentInSubobjectEditor = [SubobjectEditor = this->SubobjectEditor, SearchEditorTree, GetComponentDataStorageRowHandles](const verse::component* Component, bool bSelectUsingCtrlDown)
	{
		const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();

		for (const FSubobjectEditorTreeNodePtrType& Root : RootNodes)
		{
			if (const FSubobjectDataSubsystemContextData_TedsRow* const RootRow = Root->GetDataHandle().GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
			{
				// Search through the TreeNodes and look through FSubobjectDataSubsystemRowReferenceCollection for each visited node to find Component
				FSubobjectEditorTreeNodePtrType FoundTreeNode = nullptr;
				SearchEditorTree(SearchEditorTree, Root, [Component, GetComponentDataStorageRowHandles, &FoundTreeNode](FSubobjectEditorTreeNodePtrType TreeNode) -> void
				{
					const FSubobjectDataHandle DataHandle = TreeNode->GetDataHandle();
					if (const FSubobjectDataSubsystemContextData_TedsRow* const TRow = DataHandle.GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
					{
						const UE::Editor::DataStorage::RowHandle ComponentRowHandle = TRow->GetRow();
						const TArray<UE::Editor::DataStorage::RowHandle> FoundRows = GetComponentDataStorageRowHandles(ComponentRowHandle, Component);
						if (FoundRows.Num())
						{
							FoundTreeNode = TreeNode;
							return;
						}
					}
				});

				if (FoundTreeNode)
				{
					if (!SubobjectEditor->GetSelectedNodes().Contains(FoundTreeNode))
					{
						SubobjectEditor->SelectNode(FoundTreeNode, bSelectUsingCtrlDown);
					}
					return;
				}
			}
		}
	};


	if (!bSelectionDirty)
	{
		// Handle selection for ghost rows (FPrefabRemovedEntityTag / FPrefabRemovedComponentColumn). These don't back a UObject and
		// shouldn't drive typed-element selection. Leave the selection iff only ghost rows are selected so right-click context menus
		// stay valid for ghost rows.
		bool bAnyLiveRow = false;
		bool bAnyGhostRow = false;
		HierarchyViewer->ForEachSelectedRow([this, &bAnyLiveRow, &bAnyGhostRow](UE::Editor::DataStorage::RowHandle Row)
		{
			// Once any live row is found, the outer "ghost-only selection" check is false
			if (bAnyLiveRow)
			{
				return;
			}

			if (DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				bAnyLiveRow = true;
			}
			else if (DataStorage->HasColumns<FPrefabRemovedEntityTag>(Row) || DataStorage->HasColumns<FPrefabRemovedComponentColumn>(Row))
			{
				bAnyGhostRow = true;
			}
		});

		if (bAnyGhostRow && !bAnyLiveRow)
		{
			return;
		}

		ClearSelection();
	
		TArray<verse::component*> SelectedComponents;

		HierarchyViewer->ForEachSelectedRow([this, &SelectedComponents](UE::Editor::DataStorage::RowHandle Row)
		{
			if (FTypedElementUObjectColumn* Object = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				if (verse::entity* Entity = Cast<verse::entity>(Object->Object.Get()))
				{
					SelectEntity(Entity, ESelectionType::Append);
				}
				else if (verse::component* Component = Cast<verse::component>(Object->Object.Get()))
				{
					// Add components to TypedElementSelectionSet
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Component, /*bAllowCreate =*/ true);
					SelectEntities(Handle.IsSet() ? MakeArrayView(&Handle, 1) : TArrayView<FTypedElementHandle>(), ESelectionType::Append);

					SelectedComponents.Add(Component);
				}
			}
		});

		// Select Components in Subobject Editor
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis = SharedThis(this).ToWeakPtr(), SelectComponentInSubobjectEditor, SelectedComponents](float Delta) -> bool
		{
			if (TSharedPtr<FEntityPrefabToolkit> This = WeakThis.Pin())
			{
				UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(This->PrefabEditorScopeRow);

				This->SubobjectEditor->ClearSelection();

				const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = This->SubobjectEditor->GetRootNodes();

				// Incompatible when the selected components belong to a different entity type than what the outliner resolved (No root node found for the selected components)
				This->bComponentSelectionValid = !(RootNodes.IsEmpty() && SelectedComponents.Num() > 0);

				for (const verse::component* Component : SelectedComponents)
				{
					SelectComponentInSubobjectEditor(Component, true);
				}
			}
			return false;
		}));
	}
}

void FEntityPrefabToolkit::GetHierarchyViewerCustomMapping(const FName& InHierarchyId, const UE::Editor::DataStorage::RowHandle InRow, UE::Editor::DataStorage::FMapKey& OutMapKey) const
{
	using namespace UE::Editor::DataStorage;
	if (DataStorage)
	{
		const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(InRow);
		const FTypedElementLabelColumn* LabelColumn = DataStorage->GetColumn<FTypedElementLabelColumn>(InRow);
    	
		if (LabelColumn && ObjectColumn && ObjectColumn->Object.IsValid())
		{
			// Entities need a name that is unique for each instance across both re-instancing and renaming for.
			// To achieve the former (unique per instance) we use the asset path of the containing prefab so two different instances of an entity
			// in two different prefabs are uniquely identifiable.
			// To achieve the latter (unique across re-instance+rename) we use the suffix part of the entity name which is stable and does not change
			UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
			FSoftObjectPath ObjectPath = FSoftObjectPath::ConstructFromObject(ObjectColumn->Object.Get());
    		
			if(const FUObjectIdNameColumn* IdNameColumn = DataStorage->GetColumn<FUObjectIdNameColumn>(InRow))
		{
				if (UE::EntityNameHelpers::ParseUniversallyUniqueObjectName(IdNameColumn->IdName, &Result))
			{
					OutMapKey = FMapKey(FString::Printf(TEXT("%s:%s"),
								*ObjectPath.GetAssetPath().ToString(),
								*LabelColumn->Label.Mid(Result.SuffixIndex)));
					return;
				}
			}
    		
			// If we can't get the GUID, just use the ObjectPath instead (since the root prefab can't rename in the outliner,
			// it shouldn't need it to persist row data and should expand when seen as a new prefab if renamed elsewhere)
			OutMapKey = FMapKey(ObjectPath);
		}
	}
	// Default to data row mapping if some other object by keeping the OutMapKey unset
}

void FEntityPrefabToolkit::OnModelChanged()
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !HierarchyViewer.IsValid())
	{
		return;
	}
	
	const FRowHandleArrayView TotalRows = PrefabEditorWorldNode->GetRows();
	OutlinerTotalItemCount = TotalRows.Num();
	OutlinerVisibleCount = HierarchyViewer->GetVisibleRowCount();
	OutlinerSelectedCount = HierarchyViewer->GetSelectedRowCount();

	// Visible vs total mismatch implies a search/filter is narrowing the view. We can skip evaluating the
	// number of prefabs and entities since they will not display on the count widget
	if (OutlinerVisibleCount < OutlinerTotalItemCount)
	{
		return;
	}

	// We could potentially go through Storage->FilterRowsBy() but it's faster to be able to combine checks and loop only once
	OutlinerPrefabCount = 0;
	OutlinerEntityCount = 0;
	for(const RowHandle Row : TotalRows)
	{
		if (DataStorage->HasColumns<FEntityTag>(Row))
		{
			if (DataStorage->HasColumns<FPrefabColumn>(Row))
			{
				OutlinerPrefabCount++;
			}
			else
			{
				OutlinerEntityCount++;
			}
		}
	}
}

FText FEntityPrefabToolkit::GetOutlinerStatusBarText() const
{
	if (OutlinerTotalItemCount == 0)
	{
		return FText::GetEmpty();
	}
	
	if (OutlinerVisibleCount < OutlinerTotalItemCount)
	{
		if (OutlinerVisibleCount == 0)
		{
			return FText::Format(
				LOCTEXT("OutlinerStatus_NoMatching", "No matching items ({0} total)"), OutlinerTotalItemCount);
		}

		if (OutlinerSelectedCount > 0)
		{
			return FText::Format(
				LOCTEXT("OutlinerStatus_ShowingOfSelected", "Showing {0} of {1} {1}|plural(one=item,other=items) ({2} selected)"),
				OutlinerVisibleCount, OutlinerTotalItemCount, OutlinerSelectedCount);
		}

		return FText::Format(
			LOCTEXT("OutlinerStatus_ShowingOf", "Showing {0} of {1} {1}|plural(one=item,other=items)"),
			OutlinerVisibleCount, OutlinerTotalItemCount);
	}
	
	if (OutlinerSelectedCount > 0)
	{
		return FText::Format(LOCTEXT("OutlinerStatus_TotalCountWithSelected", 
		"{0} {0}|plural(one=item,other=items): {1} {1}|plural(one=prefab,other=prefabs), {2} {2}|plural(one=entity,other=entities) ({3} selected)"),
		OutlinerTotalItemCount, OutlinerPrefabCount, OutlinerEntityCount, OutlinerSelectedCount);
	}
	
	return FText::Format(LOCTEXT("OutlinerStatus_TotalCount", 
		"{0} {0}|plural(one=item,other=items): {1} {1}|plural(one=prefab,other=prefabs), {2} {2}|plural(one=entity,other=entities)"),
		OutlinerTotalItemCount, OutlinerPrefabCount, OutlinerEntityCount);
}

void FEntityPrefabToolkit::OnToggleShowFilteredParentHierarchy(bool bInShowParentRowsWhenFiltered) const
{
	if (UEntityPrefabEditorSettings* const Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
	{
		Settings->bShowParentRowsWhenFiltered = bInShowParentRowsWhenFiltered;
		Settings->SaveConfig();
	}

	if (HierarchyViewer)
	{
		HierarchyViewer->OnToggleShowFilteredParentHierarchy();
	}
}

void FEntityPrefabToolkit::OnToggleExpandNewRows(bool bInExpandNewRows) const
{
	if (UEntityPrefabEditorSettings* const Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
	{
		Settings->bExpandNewRows = bInExpandNewRows;
		Settings->SaveConfig();
	}

	if (HierarchyViewer)
	{
		HierarchyViewer->OnToggleExpandNewRows();
	}
}

void FEntityPrefabToolkit::AddReferencedObjects(FReferenceCollector& Collector)
{
	// References to entity are replaced during verse recompile
	// Collect these references for automagic replacement
	
	for (TWeakObjectPtr<verse::entity>& SelectedObjectWeak : PreviousFrameSelection)
	{
		Collector.AddReferencedObject(SelectedObjectWeak);
	}

	Collector.AddReferencedObject(RootEntity);
}

FString FEntityPrefabToolkit::GetReferencerName() const
{
	return TEXT("FEntityPrefabToolkit");
}

bool FEntityPrefabToolkit::CanDuplicateSelectedEntities() const
{
	return CanCopySelectedEntities();
}

void FEntityPrefabToolkit::FocusOnSelection()
{
	FocusOnSelection(EditorModeManager->GetFocusedViewportClient());
}

void FEntityPrefabToolkit::FocusOnSelection(FEditorViewportClient* TargetedClient)
{
	if (!TargetedClient)
	{
		return;
	}

	// Helper that falls back to a focus-on-point if the box is empty
	auto FocusOnBox = [this, TargetedClient](const FBoxSphereBounds& BoxSphere)
	{
		if (!TargetedClient)
		{
				return;
		}

		if (BoxSphere.BoxExtent.IsNearlyZero())
		{
			FocusOnClickedPoint(TargetedClient, BoxSphere.Origin);
			return;
		}

		TargetedClient->FocusViewportOnBox(BoxSphere.GetBox());
	};

	TArray<TWeakObjectPtr<verse::entity>> Entities = QuerySelectedEntities();

	if (Entities.IsEmpty())
	{
		// If we don't have a selection, try to focus on the whole prefab
		if (verse::entity* Entity = GetRootEntity())
		{
			FBoxSphereBounds Bounds;
			UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
			Options.bIncludeOwnedEntities = true;

			if (UE::SceneGraphUtil::GetEntityBounds(Entity, Bounds, Options))
			{
				FocusOnBox(Bounds);
			}
		}
		return;
	}
	// If we got here, we have a selection

	// Use selection to try to get bounds to focus on. These might not exist if the selected entities 
	// didn't have meshes.
	FBoxSphereBounds CombinedBounds;
	bool bHaveBounds = false;
	for (TWeakObjectPtr<verse::entity>& Entity : Entities)
	{
		if (!Entity.IsValid())
		{
			continue;
		}

		FBoxSphereBounds EntityBounds;
		UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
		Options.bIncludeOwnedEntities = EntityPrefabToolkitLocals::CVarFocusTargetsSubtree->GetBool();

		bool bSuccess = UE::SceneGraphUtil::GetEntityBounds(Entity.Get(), EntityBounds, Options);
		if (!bSuccess)
		{
			continue;
		}

		// If successful, merge in the bounds
		if (!bHaveBounds)
		{
			CombinedBounds = EntityBounds;
			bHaveBounds = true;
		}
		else
		{
			CombinedBounds = CombinedBounds + EntityBounds;
		}
	}

	if (bHaveBounds)
	{
		FocusOnBox(CombinedBounds);
	}
}

void FEntityPrefabToolkit::FocusOnClickedPoint(FEditorViewportClient* TargetedClient, const FVector3d& Location)
{
	if (!TargetedClient)
	{
		return;
	}

	float FocusBoxExtents = FMath::Max(0, EntityPrefabToolkitLocals::CVarFocusPointExtents->GetFloat());

	FBox FocusBox(Location - FocusBoxExtents, Location + FocusBoxExtents);
	TargetedClient->FocusViewportOnBox(FocusBox);
}

void FEntityPrefabToolkit::ExpandWithParentsInOutliner(verse::entity* Entity)
{
	using namespace UE::Editor::DataStorage;

	// We'll only support this for the new outliner since the old one will be phased out
	if (!EntityPrefabToolkitLocals::UseTedsHierarchyViewer())
	{
		return;
	}

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!ensure(Compatibility && Storage && IsValid(Entity)))
	{
		return;
	}

	RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);
	if (!ensure(Row != InvalidRowHandle))
	{
		return;
	}

	if (ensure(HierarchyViewer))
	{
		HierarchyViewer->ExpandWithParents(Row);
	}
}

AssetEditorViewportFactoryFunction FEntityPrefabToolkit::GetViewportDelegate()
{
	return [this](const FAssetEditorViewportConstructionArgs& InArgs) -> TSharedRef<SAssetEditorViewport>
		{
			return SNew(SEntityPrefabViewport, InArgs)
				.AssetEditorToolkit(StaticCastSharedRef<FEntityPrefabToolkit>(AsShared()))
				.PreviewScene(AdvancedPreviewScene.Get());
		};
}

TSharedPtr<FEditorViewportClient> FEntityPrefabToolkit::CreateEditorViewportClient() const
{
	return nullptr;
}

TSharedPtr<FEditorViewportTabContent> FEntityPrefabToolkit::CreateEditorViewportTabContent() const
{
	return MakeShared<FEntityPrefabViewportTabContent>();
}

void FEntityPrefabToolkit::OnEditorModeManagerSelectionChanged(const UTypedElementSelectionSet* InSelectionSet)
{
	bSelectionDirty = true;
}

void FEntityPrefabToolkit::PreEditorModeManagerSelectionChanged(const UTypedElementSelectionSet* InSelectionSet)
{
	if (DetailsView)
	{
		// See comment inside the OnRemove<FTypedElementSelectionColumn> query
		DetailsView->SetObjects(TArray<UObject*>({}));
	}
}

void FEntityPrefabToolkit::PostInitAssetEditor()
{
	EditorModeManager->SetDefaultMode(FAssetEdModes::EM_AssetDefault);

	// Set up our prefab to be edited.
	// TODO: This setup might be better to do somewhere in the asset editor class instead.
	{
		UEntityPrefab* EntityPrefab = Cast<UEntityPrefab>(GetEditingObject());
		checkf(EntityPrefab && EntityPrefab->GeneratedClass, TEXT("Expecting a valid entity prefab"));

		// TODO: Revisit this. Currently, the entity we place into the world is the CDO itself, which seems
		// a bit suspect, though it probably comes with some advantages.
		RootEntity = CastChecked<verse::entity>(EntityPrefab->GeneratedClass.Get()->GetDefaultObject());

		UWorld* World = AdvancedPreviewScene->GetWorld();
		checkf(World, TEXT("The preview scene and the world should be set up on toolkit construction."));
		TNotNull<ALevelEntity*> LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel);

		// The prefab editor world is purely temporary, so we don't want to save it or its transactions:
		ForEachObjectWithOuter(World, [](UObject* Object)
		{
			if (Object)
			{
				Object->SetFlags(RF_Transient);
				if (!Object->IsA<AActor>()) // Actors are expected to be transactional by the engine.
				{
					Object->ClearFlags(RF_Transactional);
				}
			}
		});
		
		LevelEntity->AddEntity(RootEntity.Get());

		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			RootProxyActor = LevelEntity->GetEntityProxyFromEntity(RootEntity.Get());
		}

		if (TabManager && TabManager->FindExistingLiveTab(FBaseAssetToolkit::ViewportTabID))
		{
			FocusOnSelection();
		}

		// The viewports were created before the root entity existed, so they only learn about it here. Panes created after
		// this point pick the columns up in ConfigureViewportWidgetRow instead.
		ForEachViewportWidgetRow([this](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
		{
			AddRootEntityColumnsToViewportWidgetRow(WidgetRow);
			return true;
		});

		// Initialize the viewport interactions for every viewport that supports it (i.e has FViewportInteractionSetupColumn)
		ForEachViewportWidgetRow([](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
		{
			const FViewportInteractionSetupColumn* InteractionColumn = Storage.GetColumn<FViewportInteractionSetupColumn>(WidgetRow);
			if (!InteractionColumn)
			{
				return true;
			}

			if (const TSharedPtr<FSimpleDelegate> OnInitializeInteraction = InteractionColumn->OnInitializeInteraction)
			{
				OnInitializeInteraction->ExecuteIfBound();
			}
			return true;
		});
	}

	// Register the prefab editor specific common action handling
	class FPrefabEditorCommonActionsCustomization : public FTypedElementCommonActionsCustomization
	{
	public:
		FPrefabEditorCommonActionsCustomization(FEntityPrefabToolkit* InToolkit)
			: Toolkit(InToolkit)
		{
		}

		//~ See UTypedElementCommonActions for API docs
		virtual bool CanDuplicateElements(ITypedElementWorldInterface* InWorldInterface, TArrayView<const FTypedElementHandle> InElementHandles) const override
		{
			return Toolkit->CanDuplicateSelectedEntities();
		}

	private:
		FEntityPrefabToolkit* Toolkit;
	};
	TSharedPtr<IToolkitHost> PinnedToolkitHost = ToolkitHost.Pin();
	TUniquePtr<FPrefabEditorCommonActionsCustomization> PrefabEditorCustomization = MakeUnique<FPrefabEditorCommonActionsCustomization>(this);
	PinnedToolkitHost->GetCommonActions()->SetDefaultInterfaceCustomization(MoveTemp(PrefabEditorCustomization));

	// Populate the editing verse scope on the scope row
	if (DataStorage && DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Scope;

		// Publish this session's scope stack with the prefab being edited
		FEditingVerseScopeEntry PrefabEntry;
		if (const UEntityPrefab* EntityPrefab = Cast<UEntityPrefab>(GetEditingObject()); EntityPrefab && EntityPrefab->GeneratedClass)
		{
			PrefabEntry.VersePath = EntityPrefab->GeneratedClass->GetVersePath().ToString();
		}
		if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
		{
			const RowHandle RootEntityRow = Compatibility->FindRowWithCompatibleObject(RootEntity);
			if (DataStorage->IsRowAvailable(RootEntityRow))
			{
				PrefabEntry.RootRow = RootEntityRow;
			}
		}
		FEditingVerseScopeStack ScopeStack;
		ScopeStack.Stack.Add(MoveTemp(PrefabEntry));
		DataStorage->SetScopeData<FEditingVerseScopeStack>(PrefabEditorScopeRow, MoveTemp(ScopeStack));
		DataStorage->SetScopeData<FEditorModeToolsScope>(PrefabEditorScopeRow, FEditorModeToolsScope{ .ModeTools = GetEditorModeManager().AsWeak()});
	}

	if(UE::Editor::DataStorage::AreEditorDataStorageFeaturesEnabled())
	{
		SetupQueries();
		SelectEntity(nullptr);
		HierarchyViewer->SetTableViewerIdentifier(RootEntity->GetFName()); // Safe to set since no UI Rows should be created at this point
	}
	else
	{
		EditorModeManager->GetEditorSelectionSet()->OnChanged().AddSP(this, &FEntityPrefabToolkit::OnEditorModeManagerSelectionChanged);
		EditorModeManager->GetEditorSelectionSet()->OnPreChange().AddSP(this, &FEntityPrefabToolkit::PreEditorModeManagerSelectionChanged);
		OnEditorModeManagerSelectionChanged(EditorModeManager->GetEditorSelectionSet());
	}

	UE::SceneGraph::OnEntityProxyActorsToggled().AddSP(this, &FEntityPrefabToolkit::OnEntityProxyActorsToggled);

	FEntityPrefabEditorContextMenu::RegisterMenuIfNeeded();

	// A viewport that has its own commands folds them into the toolkit's list so that its shortcuts work from anywhere in
	// the editor. Viewports without a command list simply do not contribute any.
	ForEachViewportWidgetRow([this](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
	{
		if (const FViewportCommandListColumn* CommandListColumn = Storage.GetColumn<FViewportCommandListColumn>(WidgetRow))
		{
			if (const TSharedPtr<FUICommandList> ViewportCommands = CommandListColumn->CommandList)
			{
				ToolkitCommands->Append(ViewportCommands.ToSharedRef());
			}
		}
		return true;
	});

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::DeleteSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanDeleteSelectedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Copy,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CopySelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanCopySelectedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Cut,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CutSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanCutSelectedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Paste,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::PasteSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanPasteCopiedEntities));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Duplicate,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::DuplicateSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanDuplicateSelectedEntities));

	ToolkitCommands->MapAction(
		FEditorViewportCommands::Get().FocusViewportToSelection,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::FocusOnSelection));

	ToolkitCommands->MapAction(
		FGenericCommands::Get().Rename,
		FExecuteAction::CreateSP(this, &FEntityPrefabToolkit::RenameSelectedEntities),
		FCanExecuteAction::CreateSP(this, &FEntityPrefabToolkit::CanRenameSelectedEntities));



	OnPackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddSP(this, &FEntityPrefabToolkit::OnPackageSaved);

	// Start with the root entity selected so that we have things in the subobject tree viewer right away
	SelectEntity(GetRootEntity());
}

void FEntityPrefabToolkit::OnPackageSaved(const FString& PackageFileName, UPackage* Package, FObjectPostSaveContext ObjectSaveContext)
{
	const UObject* const Asset = ensure(Package) ? Package->FindAssetInPackage() : nullptr;

	if (Asset)
	{
		for (const UObject* const EditingObject : GetEditingObjects())
		{
			if (EditingObject == Asset)
			{
				const TWeakPtr<ISceneOutliner> WeakOutliner = SceneOutliner;
				const UE::Editor::DataStorage::RowHandle ScopeRow = PrefabEditorScopeRow;

				// Wait a tick before trying to refresh the outliner
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakOutliner, ScopeRow](float Delta) -> bool
				{
					UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(ScopeRow);
					if (const TSharedPtr<ISceneOutliner> PinnedOutliner = WeakOutliner.Pin())
					{
						PinnedOutliner->FullRefresh();
					}
					return false;	// one-shot ticker delegate
				}));

				break;
			}
		}
	}	
}

void FEntityPrefabToolkit::CreateAddEntitySubmenu(UToolMenu* InMenu, verse::entity* OwningEntity)
{
	UE::SceneGraphEditorUIUtil::FillAddEntityMenu(InMenu, OwningEntity);
}

class FEntityDetailsPrefabSubobjectEditorUICustomization : public UE::EntityDetails::FEntityDetailsSCSEditorUICustomization
{
public:
	FEntityDetailsPrefabSubobjectEditorUICustomization();
	virtual bool HideAddComponentButton(TArrayView<UObject*> Context) const override;
	virtual bool HideBlueprintButtons(TArrayView<UObject*> Context) const override;
	virtual bool HideComponentsTree(TArrayView<UObject*> Context) const override;
	virtual bool HideComponentsFilterBox(TArrayView<UObject*> Context) const override;
};

FEntityDetailsPrefabSubobjectEditorUICustomization::FEntityDetailsPrefabSubobjectEditorUICustomization() = default;

bool FEntityDetailsPrefabSubobjectEditorUICustomization::HideAddComponentButton(TArrayView<UObject*> Context) const
{
	// Unlike the level editor, the prefab editor can never show anything except entities and can have no selection
	// The FEntityDetailsSCSEditorUICustomization will return false if there is no selected entity which would cause
	// the button to be visible if the Context Objects array is either empty or does not have entity related objects
	// Force it to be hidden always here
	return true;
}

bool FEntityDetailsPrefabSubobjectEditorUICustomization::HideBlueprintButtons(TArrayView<UObject*> Context) const
{
	// Unlike the level editor, the prefab editor can never show anything except entities and can have no selection
	// The FEntityDetailsSCSEditorUICustomization will return false if there is no selected entity which would cause
	// the button to be visible if the Context Objects array is either empty or does not have entity related objects
	// Force it to be hidden always here
	return true;
}

bool FEntityDetailsPrefabSubobjectEditorUICustomization::HideComponentsTree(TArrayView<UObject*> Context) const
{
	return UE::Editor::SceneGraph::IsCardlayoutEnabled();
}
	
bool FEntityDetailsPrefabSubobjectEditorUICustomization::HideComponentsFilterBox(TArrayView<UObject*> Context) const
{
	return UE::Editor::SceneGraph::IsCardlayoutEnabled();
}

void FEntityPrefabToolkit::CreateWidgets()
{
	// Push the prefab editor context so child widgets (e.g. SSubobjectBlueprintEditor)
	// see it as their parent via GetCurrentScope() during construction.
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	FBaseAssetToolkit::CreateWidgets();

	if (TSharedPtr<FEntityPrefabViewportTabContent> PrefabViewportTabContent = StaticCastSharedPtr<FEntityPrefabViewportTabContent>(ViewportTabContent))
	{
		PrefabViewportTabContent->SetConfigureWidgetRowDelegate(
			FConfigurePrefabViewportWidgetRow::CreateSP(this, &FEntityPrefabToolkit::ConfigureViewportWidgetRow));
	}

	if (!UE::Editor::SceneGraph::IsCardlayoutEnabled())
	{
		// The right column holds the override widget as an "
		DetailsView->SetRightColumnMinWidth(44);
	}

	SAssignNew(SubobjectEditor, SSubobjectBlueprintEditor)
		.ObjectContext(this, &FEntityPrefabToolkit::GetSubobjectEditorContextObject)
		.OnSelectionUpdated(this, &FEntityPrefabToolkit::OnSubobjectEditorSelectionChanged);
	
	SubobjectEditor->SetSelectionSet(EditorModeManager->GetEditorSelectionSet());
	SubobjectEditor->SetUICustomization(MakeShared<FEntityDetailsPrefabSubobjectEditorUICustomization>());
	DetailsView->SetObjectFilter(MakeShared<FEntityDetailsViewObjectFilter>(FEntityDetailsViewObjectFilter::EComponentRedirection::OwnerActor));

	TSharedPtr<FEntityDetailsViewObjectFilter> ObjectFilter = MakeShared<FEntityDetailsViewObjectFilter>(
		FEntityDetailsViewObjectFilter::EComponentRedirection::OwnerActor);
	DetailsView->SetObjectFilter(ObjectFilter);

	// We would like to update the gizmo position as transforms are edited in the detail panel. The solution here
	//  is not perfect because it doesn't update as transform entries are scrubbed, only once the scrubbing ends.
	//  However this seems nicer/simpler than other approaches, which would likely be either to listen to PostEditChange
	//  events on selected objects (which would require changing what we're listening to as selection changes) or
	//  querying TEDS for selection every time we get the pivot via FEntityPrefabEditorViewportClient::GetWidgetLocation().
	//  For reference, blueprint editor holds cached selection and uses it in FSCSEditorViewportClient::GetWidgetLocation,
	//  and level editor gets an update from GUnrealEd->UpdatePivotLocationForSelection() being called in detail customization.
	DetailsView->OnFinishedChangingProperties().AddSPLambda(this, [this](const FPropertyChangedEvent&) 
	{ 
		UpdateGizmoPivotLocation(QuerySelectedEntities(), QuerySelectedComponents());
	});

	// For now, the display manager gets created in the filter and has to be retrieved from there
	TSharedPtr<FEntityDetailsDisplayManager> DisplayManager = StaticCastSharedPtr<FEntityDetailsDisplayManager>(ObjectFilter->GetDisplayManager());
	DisplayManager->OnComponentListModified.AddSPLambda(this, [this](FEntityDetailsDisplayManager*) 
	{
		ForEachViewportWidgetRow([](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle WidgetRow)
			{
				const FViewportInvalidationColumn* InvalidationColumn = Storage.GetColumn<FViewportInvalidationColumn>(WidgetRow);
				if (InvalidationColumn && InvalidationColumn->OnInvalidate)
				{
					InvalidationColumn->OnInvalidate->Broadcast();
				}
				return true;
			});
	});

	if (EntityPrefabToolkitLocals::CVarDisconnectLevelEditorHooksInPrefabEditor->GetBool() == false)
	{
		FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
		LevelEditor.OnComponentsEdited().AddRaw(this, &FEntityPrefabToolkit::OnComponentsEdited);
	}
	
	FSceneOutlinerInitializationOptions SceneOutlinerOptions;
	SceneOutlinerOptions.bShowTransient = true;

	SceneOutlinerOptions.OutlinerIdentifier = TEXT("EntityPrefabOutliner");
	SceneOutlinerOptions.FilterBarOptions.bUseSharedSettings = false;

	SceneOutlinerOptions.Filters->Add(MakeShared<FEntityPrefabFilter>());
	UWorld* World = AdvancedPreviewScene->GetWorld();
	SceneOutlinerOptions.ModeFactory = FCreateSceneOutlinerMode::CreateLambda([SpecifiedWorld = TWeakObjectPtr<UWorld>(World), EntityPrefabEditor = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared())](SSceneOutliner* Outliner)
	{
		return new FEntityPrefabOutlinerMode(Outliner, EntityPrefabEditor, SpecifiedWorld);
	});

	FSceneOutlinerModule& SceneOutlinerModule = FModuleManager::Get().LoadModuleChecked<FSceneOutlinerModule>("SceneOutliner");
	SceneOutliner = SceneOutlinerModule.CreateSceneOutliner(SceneOutlinerOptions);
	
	CreateHierarchyViewer();
}

void FEntityPrefabToolkit::CreateEditorModeManager()
{
	EditorModeManager = MakeShared<EntityPrefabToolkitLocals::FTedsEditorModeManager>(GetTEDSSelectionSetName());

	// Set our advanced preview scene in the EditorModeManager
	StaticCastSharedPtr<FAssetEditorModeManager>(EditorModeManager)->SetPreviewScene(AdvancedPreviewScene.Get());

	// Hook up the new ITF gizmos and all toggling
	auto ApplyITFViewportInteractionsSetting = [](FEditorModeTools& ModeTools)
		{
			const bool bEnabled = EntityPrefabToolkitLocals::CVarUseITFViewportInteractions->GetBool();
			ModeTools.SetSupportsViewportITF(bEnabled);
			if (UModeManagerInteractiveToolsContext* ToolsContext = ModeTools.GetInteractiveToolsContext())
			{
				ToolsContext->SetViewportInteractionsEnabled(bEnabled);
			}
		};

	EntityPrefabToolkitLocals::CVarUseITFViewportInteractions->OnChangedDelegate().AddSPLambda(this,
		[ApplyITFViewportInteractionsSetting, ModeTools = TWeakPtr<FEditorModeTools>(EditorModeManager)](IConsoleVariable*)
		{
			if (TSharedPtr<FEditorModeTools> ModeToolsPin = ModeTools.Pin())
			{
				ApplyITFViewportInteractionsSetting(*ModeToolsPin);
			}
		});

	ApplyITFViewportInteractionsSetting(*EditorModeManager);
}

void FEntityPrefabToolkit::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	FBaseAssetToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(OutlinerTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_Outliner))
		.SetDisplayName(LOCTEXT("Outliner", "Outliner"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"));

	InTabManager->RegisterTabSpawner(PreviewSettingsTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_PreviewSceneSettings))
		.SetDisplayName(LOCTEXT("PreviewSceneTab", "Preview Scene Settings"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

	InTabManager->RegisterTabSpawner(ClassSettingsTabID, FOnSpawnTab::CreateSP(this, &FEntityPrefabToolkit::SpawnTab_ClassSettings))
		.SetDisplayName(LOCTEXT("ClassSettingsTab", "Class Settings"))
		.SetGroup(AssetEditorTabsCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Toolbar.Settings"));
}

void FEntityPrefabToolkit::OnClose()
{
	// Remove the CDO RootEntity from the world to reset it.
	if (TStrongObjectPtr<verse::entity> Entity = RootEntity.Pin())
	{
		verse::entity* Parent = Entity->GetParentNative();
		checkf(Parent != nullptr, TEXT("Expected Entity to still be in the World."));

		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetLevelEntityActorChecked(Entity.Get());
			AEntityProxyActor* Proxy = LevelEntityActor->GetEntityProxyFromEntity(Entity.Get());
			checkf(Proxy != nullptr, TEXT("Expected proxy to exist."));

			LevelEntityActor->DestroyEntity(Entity.Get(), Proxy);
		}
		else
		{
			ensureMsgf(UE::SceneGraphAPI::RemoveOwnedEntity(Parent, Entity.Get()), TEXT("Expected Entity to be removed from World."));
		}

		RootEntity.Reset();
		RootProxyActor.Reset();
	}
	
	if (UEntityPrefabEditorSettings* Settings = GetMutableDefault<UEntityPrefabEditorSettings>())
	{
		Settings->SaveConfig();
	}

	// The dtor will release the world which cleans up the rest.
}

void FEntityPrefabToolkit::OnAssetsSaved(const TArray<UObject*>& SavedObjects)
{
	FBaseAssetToolkit::OnAssetsSaved(SavedObjects);

	// Update any UI as our displayed entities might have been regenerated.
	if (EntityPrefabToolkitLocals::UseTedsHierarchyViewer())
	{
		// We don't need to refresh the hierarchy viewer since the query stack will handle it on tick
	}
	else
	{
		SceneOutliner->FullRefresh();
	}
	
}

void FEntityPrefabToolkit::OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source)
{
	FAssetEditorToolkit::OnBuildViewportInteractions(Source);
	UE::Editor::ViewportInteractions::AddDefaultDragToolsInteractions(Source);
}

void FEntityPrefabToolkit::AddViewportOverlayWidget(TSharedRef<SWidget> InViewportOverlayWidget, int32 ZOrder)
{
	using namespace UE::Editor::DataStorage;

	const RowHandle WidgetRow = FindOverlayTargetViewportRow();
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (const FViewportOverlayColumn* OverlayColumn = DataStorage->GetColumn<FViewportOverlayColumn>(WidgetRow))
	{
		if (const TSharedPtr<FViewportAddOverlay> AddOverlay = OverlayColumn->AddOverlay)
		{
			AddOverlay->ExecuteIfBound(InViewportOverlayWidget, ZOrder);
		}
	}
}

void FEntityPrefabToolkit::RemoveViewportOverlayWidget(TSharedRef<SWidget> InViewportOverlayWidget)
{
	using namespace UE::Editor::DataStorage;

	const RowHandle WidgetRow = FindOverlayTargetViewportRow();
	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (const FViewportOverlayColumn* OverlayColumn = DataStorage->GetColumn<FViewportOverlayColumn>(WidgetRow))
	{
		if (const TSharedPtr<FViewportRemoveOverlay> RemoveOverlay = OverlayColumn->RemoveOverlay)
		{
			RemoveOverlay->ExecuteIfBound(InViewportOverlayWidget);
		}
	}
}

void FEntityPrefabToolkit::FindInContentBrowser_Execute()
{
	const TArray<UEntityPrefab*> SelectedPrefabs = QuerySelectedPrefabAssets();
	
	// No prefab selected. Fall back to the base toolkit behavior (browse to the asset being edited)
	if (SelectedPrefabs.IsEmpty())
	{
		FBaseAssetToolkit::FindInContentBrowser_Execute();
		return;
	}

	TArray<UObject*> AssetsToSync(SelectedPrefabs);
	GEditor->SyncBrowserToObjects(AssetsToSync);
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_Viewport(const FSpawnTabArgs& Args)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard Guard(PrefabEditorScopeRow);
	
	TSharedRef< SDockTab > DockableTab =
		SNew(SDockTab);

	const FString LayoutId = FString("EntityPrefabViewport");
	ViewportTabContent->Initialize(ViewportDelegate, DockableTab, LayoutId);

	// Ensure viewport layout configuration will persist
	DockableTab->SetOnPersistVisualState(
		SDockTab::FOnPersistVisualState::CreateSP(
			ViewportTabContent.ToSharedRef(), &FEditorViewportTabContent::SaveConfig));

	return DockableTab;
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_Details(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Scope;

	if (DataStorage)
	{
		// Remove any row from a previously spawned Details tab before replacing it
		if (DataStorage->IsRowAvailable(DetailsPanelScopeRow))
		{
			DataStorage->RemoveScopeRow(DetailsPanelScopeRow);
		}
		DetailsPanelScopeRow = DataStorage->AddScopeRow(TEXT("Prefab Editor Details Panel"));
		DataStorage->SetParentScope(DetailsPanelScopeRow, PrefabEditorScopeRow);
	}
	FPushScopeGuard PushScopeGuard(DetailsPanelScopeRow);

	const SSplitter::ESizeRule SubobjectSizeRule = UE::Editor::SceneGraph::IsCardlayoutEnabled() ? SSplitter::ESizeRule::SizeToContent : SSplitter::ESizeRule::FractionOfParent;
	TSharedPtr<SDockTab> DetailsTab = SNew(SDockTab)
		.Label(LOCTEXT("BaseDetailsTitle", "Details"))
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SSplitter)
					.MinimumSlotHeight(80.0f)
					.Orientation(Orient_Vertical)
					.Style(FAppStyle::Get(), "SplitterDark")
					.PhysicalSplitterHandleSize(2.0f)
				+ SSplitter::Slot()
				.SizeRule(SubobjectSizeRule)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(SBox)
						.Padding(FMargin(2.0f, 0.0f, 2.0f, 0.0f))
						.Content()
						[
							SubobjectEditor->AsShared()
						]
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.Padding(2.0f, 48.0f, 2.0f, 2.0f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("IncompatibleComponentsMessage", "Selected components/entities are not of the same type."))
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.Visibility_Lambda([this]() { return this->IsComponentSelectionValid() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.Padding(2.0f, 48.0f, 2.0f, 2.0f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("NoSelectionMessage", "Select an entity or component in the Prefab Outliner to view its details."))
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.Visibility_Lambda([this]()
							{
								// When the selection is invalid, hide this warning in favor of the Incompatibility message above 
								return IsComponentSelectionValid() && SubobjectEditor->GetRootNodes().IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
							})
					]
				]
				+ SSplitter::Slot()
				.SizeRule(SSplitter::ESizeRule::FractionOfParent)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						DetailsView.ToSharedRef()
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.Padding(2.0f, 24.0f, 2.0f, 2.0f)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("NoComponentSelectedMessage", "Select the root entity or a component to view its details."))
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
							.Visibility_Lambda([this]()
							{
								// Show only when an entity is selected in the outliner (root nodes populated) but no component
								// has been selected yet
								if (IsComponentSelectionValid() && !SubobjectEditor->GetRootNodes().IsEmpty() && DetailsView->GetSelectedObjects().IsEmpty())
								{
									return EVisibility::HitTestInvisible;
								}
								return EVisibility::Collapsed;
							})
					]
				]
			]
		];

	// Closing just the Details tab removes its scope row; closing the whole editor cleans scope through the destructor instead.
	DetailsTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSPLambda(
		this,
		[this](TSharedRef<SDockTab>)
		{
			if (DataStorage && DataStorage->IsRowAvailable(DetailsPanelScopeRow))
			{
				DataStorage->RemoveScopeRow(DetailsPanelScopeRow);
				DetailsPanelScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
			}
		}));

	return DetailsTab.ToSharedRef();
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_Outliner(const FSpawnTabArgs& Args)
{
	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("OutlinerTitle", "Outliner"))
		[
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			SNew(SInvalidationPanel)
			.UseDynamicInvalidation(true)
			[
#endif
				EntityPrefabToolkitLocals::UseTedsHierarchyViewer() ? HierarchyViewer->AsShared() : SceneOutliner->AsShared()
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			]
#endif
		];

	return SpawnedTab;
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_PreviewSceneSettings(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId() == PreviewSettingsTabID);

	TSharedRef<SWidget> InWidget = SNullWidget::NullWidget;
	if (AdvancedPreviewScene.IsValid())
	{
		FAdvancedPreviewSceneModule& AdvancedPreviewSceneModule = FModuleManager::LoadModuleChecked<FAdvancedPreviewSceneModule>("AdvancedPreviewScene");
		InWidget = AdvancedPreviewSceneModule.CreateAdvancedPreviewSceneSettingsWidget(AdvancedPreviewScene.ToSharedRef());
	}

	TSharedRef<SDockTab> SpawnedTab = SNew(SDockTab)
		.Label(LOCTEXT("EntityPrefabPreviewScene_TabTitle", "Preview Scene Settings"))
		[
			SNew(SBox)
				[
					InWidget
				]
		];

	return SpawnedTab;
}

TSharedRef<SDockTab> FEntityPrefabToolkit::SpawnTab_ClassSettings(const FSpawnTabArgs& Args)
{
	check(Args.GetTabId() == ClassSettingsTabID);

	// Since we're not using a real DetailsCustomization here, add some useful padding/bg colors to add table like row/column outlines
	const FMargin LabelGridLinePadding(0.f, 0.f, 1.f, 1.f);
	const FMargin ValueGridLinePadding(0.f, 0.f, 0.f, 1.f);
	const FMargin LabelContentPadding(20.f, 4.f, 10.f, 4.f);
	const FMargin ValueContentPadding(12.f, 2.f, 4.f, 2.f);

	// Resolve the verse row for the opened prefab once. The widgets below cache this
	// row for their lifetime; the row is not expected to change while the tab is open.
	const UE::Editor::DataStorage::RowHandle VerseRow = GetVerseRowForOpenedPrefab();
	const bool bHasVerseRow = (DataStorage != nullptr && DataStorage->IsRowAvailable(VerseRow));
	const EVisibility AccessRowVisibility = bHasVerseRow ? EVisibility::Visible : EVisibility::Collapsed;
	const bool bHasConstructAccess = (bHasVerseRow && RowHasConstructorAccess(VerseRow));
	const EVisibility ConstructAccessRowVisibility = bHasConstructAccess
		? EVisibility::Visible
		: EVisibility::Collapsed;

	// Scope-list rows only appear when (a) the row supports the verb and (b) the current
	// access value for that verb is Scoped. When the row isn't supported the conditions
	// can't change at runtime, so we return a static Collapsed attribute and skip the
	// per-tick lambda entirely. Otherwise the lambda re-reads the column on each tick;
	// column reads are hash lookups so this is cheap.
	UE::Editor::DataStorage::ICoreProvider* Storage = DataStorage;
	auto MakeScopedVisibility = [Storage, VerseRow](EVerseAccessSpecifierComboVerb Verb, bool bRowSupported) -> TAttribute<EVisibility>
		{
			if (!bRowSupported)
			{
				return TAttribute<EVisibility>(EVisibility::Collapsed);
			}
			return TAttribute<EVisibility>::Create(TAttribute<EVisibility>::FGetter::CreateLambda(
				[Storage, VerseRow, Verb]()
					{
						return SVerseAccessSpecifierCombo::ReadAccessValue(Storage, VerseRow, Verb) == TOptional<EVerseAccessLevel>(EVerseAccessLevel::Scoped)
							? EVisibility::Visible
							: EVisibility::Collapsed;
					}));
		};
	const TAttribute<EVisibility> ReadScopesRowVisibility = MakeScopedVisibility(EVerseAccessSpecifierComboVerb::Read, bHasVerseRow);
	const TAttribute<EVisibility> ConstructScopesRowVisibility = MakeScopedVisibility(EVerseAccessSpecifierComboVerb::Construct,
		bHasConstructAccess);

	// Each widget below opens its own FScopedTransaction around the TEDS write and calls
	// Prefab->Modify() inside that scope, so dirtying and undo registration happen at the
	// write site. The widgets receive a WeakObjectPtr<UEntityPrefab> argument so they can
	// reach the prefab without a callback hop through the toolkit.
	const TWeakObjectPtr<UEntityPrefab> WeakPrefab = Cast<UEntityPrefab>(GetEditingObject());

	return SNew(SDockTab)
		.Label(LOCTEXT("PrefabEditor_ClassSettingsTitle", "Class Settings"))
		[
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			SNew(SInvalidationPanel)
			.UseDynamicInvalidation(true)
			[
#endif
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				[
					SNew(SVerticalBox)

					// Generic Settings Header at the top of Dock Tab
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
						.Padding(FMargin(6.f, 4.f, 6.f, 4.f))
						[
							SNew(STextBlock)
							.Text(LOCTEXT("PrefabEditor_SettingsCategory", "Settings"))
							.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
						]
					]

					// Table of Class Settings properties styled similarly to a standard IDetailsViewCustomization panel
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
						.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Recessed"))
						.Padding(FMargin(0.f, 1.f, 0.f, 0.f))
						[
							SNew(SGridPanel)
							.FillColumn(1, 1.f)

							+ SGridPanel::Slot(0, 0)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_NameLabel", "Name"))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							+ SGridPanel::Slot(1, 0)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SEditableTextBox)
										.Text(this, &FEntityPrefabToolkit::GetPrefabName)
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
										.IsEnabled(false)
									]
								]
							]

							+ SGridPanel::Slot(0, 1)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_SuperclassLabel", "Superclass"))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							+ SGridPanel::Slot(1, 1)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SHorizontalBox)

										+ SHorizontalBox::Slot()
										.AutoWidth()
										[
											SNew(SEditableTextBox)
											.Text(this, &FEntityPrefabToolkit::GetPrefabSuperclassName)
											.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
											.IsReadOnly(true)
											.IsEnabled(false)
										]

										+ SHorizontalBox::Slot()
										.AutoWidth()
										.VAlign(VAlign_Center)
										.Padding(FMargin(12.f, 0.f, 0.f, 0.f))
										[
											SNew(SHyperlink)
											.Text(LOCTEXT("PrefabEditor_OpenSuperclassPrefabLabel", "Open Prefab"))
											.ToolTipText(LOCTEXT("PrefabEditor_OpenSuperclassPrefab_ToolTip", "Click to open the superclass prefab asset in the Prefab Editor."))
											.Style(FAppStyle::Get(), "Common.GotoBlueprintHyperlink")
											.OnNavigate(this, &FEntityPrefabToolkit::OpenSuperclassInPrefabEditor)
											.Visibility_Lambda([this]()
											{
												// Link is hidden when there is no superclass
												return CanOpenSuperclassInPrefabEditor() ? EVisibility::Visible : EVisibility::Hidden;
											})
										]
									]
								]
							]

							// Row 2: Access (label)
							+ SGridPanel::Slot(0, 2)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(AccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_ReadAccessLabel", "Access"))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							// Row 2: Access (value)
							+ SGridPanel::Slot(1, 2)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(AccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseAccessSpecifierCombo)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Read)
										.Prefab(WeakPrefab)
									]
								]
							]

							// Row 3: Read scope grants (label)
							+ SGridPanel::Slot(0, 3)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(ReadScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
								]
							]

							// Row 3: Read scope grants (value)
							+ SGridPanel::Slot(1, 3)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(ReadScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseScopeGrantsList)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Read)
										.Prefab(WeakPrefab)
									]
								]
							]

							// Row 4: Construct Access (label)
							+ SGridPanel::Slot(0, 4)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(ConstructAccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PrefabEditor_ConstructAccessLabel", "Construct Access"))
										.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
									]
								]
							]

							// Row 4: Construct Access (value)
							+ SGridPanel::Slot(1, 4)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(ConstructAccessRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseAccessSpecifierCombo)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Construct)
										.Prefab(WeakPrefab)
									]
								]
							]

							// Row 5: Construct scope grants (label)
							+ SGridPanel::Slot(0, 5)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(LabelGridLinePadding)
								.Visibility(ConstructScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(LabelContentPadding)
								]
							]

							// Row 5: Construct scope grants (value)
							+ SGridPanel::Slot(1, 5)
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SBox)
								.Padding(ValueGridLinePadding)
								.Visibility(ConstructScopesRowVisibility)
								[
									SNew(SBorder)
									.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryMiddle"))
									.BorderBackgroundColor(FAppStyle::Get().GetSlateColor("Colors.Panel"))
									.HAlign(HAlign_Left)
									.VAlign(VAlign_Center)
									.Padding(ValueContentPadding)
									[
										SNew(SVerseScopeGrantsList)
										.Storage(DataStorage)
										.VerseRow(VerseRow)
										.Verb(EVerseAccessSpecifierComboVerb::Construct)
										.Prefab(WeakPrefab)
									]
								]
							]
						]
					]
				]
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
			]
#endif
		];
}

FText FEntityPrefabToolkit::GetPrefabName() const
{
	const UObject* EditingObj = GetEditingObject();
	return EditingObj ? FText::FromString(EditingObj->GetName()) : FText::GetEmpty();
}

FText FEntityPrefabToolkit::GetPrefabSuperclassName() const
{
	const UBlueprint* Blueprint = Cast<UBlueprint>(GetEditingObject());
	if (Blueprint && Blueprint->ParentClass)
	{
		return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(Blueprint->ParentClass);
	}
	return FText::GetEmpty();
}

void FEntityPrefabToolkit::OpenSuperclassInPrefabEditor() const
{
	const UBlueprint* Blueprint = Cast<UBlueprint>(GetEditingObject());
	if (Blueprint && Blueprint->ParentClass)
	{
		if (UObject* ClassGeneratedBy = Blueprint->ParentClass->ClassGeneratedBy)
		{
			if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
			{
				AssetEditorSubsystem->OpenEditorForAsset(ClassGeneratedBy);
			}
		}
	}
}

bool FEntityPrefabToolkit::CanOpenSuperclassInPrefabEditor() const
{
	const UBlueprint* Blueprint = Cast<UBlueprint>(GetEditingObject());
	return Blueprint && Blueprint->ParentClass && Blueprint->ParentClass->ClassGeneratedBy != nullptr;
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::GetVerseRowForOpenedPrefab() const
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage == nullptr)
	{
		return InvalidRowHandle;
	}

	const UBlueprint* Prefab = Cast<UBlueprint>(GetEditingObject());
	if (Prefab == nullptr || Prefab->GeneratedClass == nullptr)
	{
		return InvalidRowHandle;
	}

	const UE::Core::FVersePath VersePath = Prefab->GeneratedClass->GetVersePath();
	if (!VersePath.IsValid())
	{
		return InvalidRowHandle;
	}

	const FString PathString = VersePath.ToString();
	const RowHandle Row = DataStorage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(FStringView(PathString)));
	if (!DataStorage->IsRowAvailable(Row) || !IsVerseClassOrInterfaceRow(*DataStorage, Row))
	{
		return InvalidRowHandle;
	}

	return Row;
}

bool FEntityPrefabToolkit::RowHasConstructorAccess(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage == nullptr || !DataStorage->IsRowAvailable(Row))
	{
		return false;
	}
	return DataStorage->HasColumns<FVersePathConstructorAccessColumn>(Row);
}

void FEntityPrefabToolkit::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("FEntityPrefabToolkit::Tick");

	using namespace UE::Editor::DataStorage;

	// Push the prefab editor context so child operations see it
	Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	bool bAnyComponentSelected = false;

	if (bSelectionDirty)
	{
		if (EntityPrefabToolkitLocals::UseTedsHierarchyViewer())
		{
			HierarchyViewer->ClearSelection();
		}

		TArray<TWeakObjectPtr<verse::entity>> NewSelection = QuerySelectedEntities();

		int32 NewSize = Algo::RemoveIf(NewSelection, [](TWeakObjectPtr<verse::entity> WeakPtr)
		{
			return WeakPtr.Get() == nullptr;
		});
		NewSelection.SetNum(NewSize);

		TArray<TWeakObjectPtr<verse::component>> NewComponentSelection = QuerySelectedComponents();
		int32 NewComponentArraySize = Algo::RemoveIf(NewComponentSelection, [](TWeakObjectPtr<verse::component> WeakPtr)
		{
			return WeakPtr.Get() == nullptr;
		});
		NewComponentSelection.SetNum(NewComponentArraySize);
		bAnyComponentSelected = (NewComponentSelection.Num() > 0);

		if (EntityPrefabToolkitLocals::UseTedsHierarchyViewer())
		{
			const ICompatibilityProvider* Compat = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);

			for (const TWeakObjectPtr<verse::entity>& Entity : NewSelection)
			{
				RowHandle Row = Compat->FindRowWithCompatibleObject(Entity.Get());

				if (DataStorage->IsRowAvailable(Row))
				{
					HierarchyViewer->SetSelection(Row, true, ESelectInfo::Direct);
					HierarchyViewer->ScrollIntoView(Row);
				}
			}

			for (const TWeakObjectPtr<verse::component>& Component : NewComponentSelection)
			{
				const RowHandle Row = Compat->FindRowWithCompatibleObject(Component.Get());
				if (DataStorage->IsRowAvailable(Row))
				{
					HierarchyViewer->SetSelection(Row, true, ESelectInfo::Direct);
				}
			}
		}
		else
		{
			// Let the Outliner know that the selection was updated
			SceneOutliner->SetSelection([&NewSelection](ISceneOutlinerTreeItem& InItem) -> bool
			{
				if (UE::SceneGraph::AreEntityProxyActorsEnabled())
				{
					if(FActorTreeItem* ActorTreeItem = InItem.CastTo<FActorTreeItem>())
					{
						if (AEntityProxyActor* ProxyActor = Cast<AEntityProxyActor>(ActorTreeItem->Actor.Get()))
						{
							return ProxyActor->GetEntity() && NewSelection.Contains(ProxyActor->GetEntity());
						}
					}
				}
				return false;
			});
		}

		auto ComponentIsSelected = [this](TNotNull<const verse::component*> Component)
		{
			if (!IsComponentSelectionValid())
			{
				return false;
			}

			if (EntityPrefabToolkitLocals::UseTedsHierarchyViewer())
			{
				const ICompatibilityProvider* const Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
				const RowHandle Row = Compatibility->FindRowWithCompatibleObjectExplicit(Component);
				return DataStorage->HasColumns<FTypedElementSelectionColumn>(Row);
			}

			return false;
		};

		for (TWeakObjectPtr<verse::entity> SelectedEntityWeak : PreviousFrameSelection)
		{
			verse::entity* Entity = SelectedEntityWeak.Get();
			// Note that in cases such as undoing the duplication of an entity, PreviousFrameSelection 
			//  may hold an entity that no longer exists, hence these checks 
			if (IsValid(Entity) && Entity->GetWorld())
			{
				UE::SceneGraphUtil::UpdateSelectionRenderData(Entity);
			}
		}

		for (const TWeakObjectPtr<verse::component> SelectedComponentWeak : PreviousFrameComponentSelection)
		{
			if (verse::component* const Component = SelectedComponentWeak.Get())
			{
				Component->SetRenderAsSelected(ComponentIsSelected(Component));		
			}
		}

		for (TWeakObjectPtr<verse::entity> SelectedEntityWeak : NewSelection)
		{
			if (verse::entity* Entity = SelectedEntityWeak.Get())
			{
				UE::SceneGraphUtil::UpdateSelectionRenderData(Entity);
			}
		}

		for (const TWeakObjectPtr<verse::component> SelectedComponentWeak : NewComponentSelection)
		{
			if (verse::component* const Component = SelectedComponentWeak.Get())
			{
				Component->SetRenderAsSelected(ComponentIsSelected(Component));
			}
		}


		UpdateGizmoPivotLocation(NewSelection, NewComponentSelection);

		PreviousFrameSelection = MoveTemp(NewSelection);
		PreviousFrameComponentSelection = MoveTemp(NewComponentSelection);

		bNeedsRefresh = true;
	}

	if (bNeedsRefresh)
	{
		SubobjectEditor->PrePotentialTargetChange();
		SubobjectEditor->UpdateTree();

		// Scroll to the new component selection. Must happen after UpdateTree() since this rebuilds all FSubobjectEditorTreeNode objects
		// and re-applies selection. GetSelectedNodes() called before UpdateTree() would return stale results causing RequestScrollIntoView to fail
		if (bSelectionDirty && bAnyComponentSelected)
		{
			const TArray<FSubobjectEditorTreeNodePtrType> SelectedNodes = SubobjectEditor->GetSelectedNodes();
			if (!SelectedNodes.IsEmpty())
			{
				if (TSharedPtr<SSubobjectEditorDragDropTree> Tree = SubobjectEditor->GetDragDropTree())
				{
					Tree->RequestScrollIntoView(SelectedNodes[0]);
				}
			}
		}

		if (bSelectionDirty && !bAnyComponentSelected)
		{
			SubobjectEditor->SelectDefaultSubobject();
		}

		UpdateGizmoPivotLocation(QuerySelectedEntities(), QuerySelectedComponents());

		// Invalidate all viewports
		ForEachViewportWidgetRow([](ICoreProvider& Storage, RowHandle WidgetRow)
			{
				const FViewportInvalidationColumn* InvalidationColumn = Storage.GetColumn<FViewportInvalidationColumn>(WidgetRow);
				if (InvalidationColumn && InvalidationColumn->OnInvalidate)
				{
					InvalidationColumn->OnInvalidate->Broadcast();
				}
				return true;
			});

		// Invalidate thumbnail if the thumbnail renderer is enabled
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityPrefabEditor.EnablePrefabThumbnails"));
		
		if(CVar && CVar->GetBool())
		{
			if (UEntityPrefab* EntityPrefab = Cast<UEntityPrefab>(GetEditingObject()))
			{
				UEntityPrefabThumbnailRenderer::PrefabChanged(EntityPrefab);
			}
		}
	}
	if (bSelectionDirty)
	{
		bSelectionDirty = false;
	}
	if (bNeedsRefresh)
	{
		bNeedsRefresh = false;
	}

	if (bRebuildFilters)
	{
		TArray<TSharedPtr<FTedsFilter>> Filters;
		CreateFilters(Filters);
		HierarchyViewer->ReplaceFilters(Filters);
		bRebuildFilters = false;
	}

	if (UWorld* World = AdvancedPreviewScene->GetWorld())
	{
		World->Tick(LEVELTICK_All, DeltaTime);
	}
}

TStatId FEntityPrefabToolkit::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FEntityPrefabToolkit, STATGROUP_Tickables);
}

void FEntityPrefabToolkit::ForEachViewportWidgetRow(TFunctionRef<bool(UE::Editor::DataStorage::ICoreProvider&, UE::Editor::DataStorage::RowHandle)> Action) const
{
	using namespace UE::Editor::DataStorage;

	if (!ViewportTabContent || !DataStorage)
	{
		return;
	}

	const TMap<FName, TSharedPtr<IEditorViewportLayoutEntity>>* ViewportLayoutEntities = ViewportTabContent->GetViewports();
	if (!ViewportLayoutEntities)
	{
		return;
	}

	for (const TPair<FName, TSharedPtr<IEditorViewportLayoutEntity>>& ViewportPair : *ViewportLayoutEntities)
	{
		if (!ViewportPair.Value.IsValid())
		{
			continue;
		}

		// Every pane of this editor is created by FEntityPrefabViewportLayout::FactoryViewport, so this cast is on our
		// own layout entity type.
		const TSharedPtr<FEntityPrefabViewportLayoutEntity> LayoutEntity =
			StaticCastSharedPtr<FEntityPrefabViewportLayoutEntity>(ViewportPair.Value);

		const RowHandle WidgetRow = LayoutEntity->GetWidgetRow();
		if (DataStorage->IsRowAvailable(WidgetRow))
		{
			if (!Action(*DataStorage, WidgetRow))
			{
				return;
			}
		}
	}
}

void FEntityPrefabToolkit::ConfigureViewportWidgetRow(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	if (DataStorage->IsRowAvailable(PrefabEditorScopeRow))
	{
		DataStorage->SetParentScope(WidgetRow, PrefabEditorScopeRow);
	}

	// TODO: ModeManager should be stored on the scope row instead so all widgets can re-use it
	DataStorage->AddColumn(WidgetRow, FPrefabEditorModeManagerColumn{ .ModeManager = EditorModeManager.Get() });
	DataStorage->AddColumn(WidgetRow, FPrefabEditorPreviewSceneColumn{ .PreviewScene = AdvancedPreviewScene.Get() });

	// The private channel the built-in viewport uses, because FEntityPrefabEditorViewportClient's constructor needs the
	// concrete toolkit. A viewport from another plugin cannot see this column's type and does not need to.
	DataStorage->AddColumn(WidgetRow, FPrefabEditorToolkitColumn{ .Toolkit = StaticCastSharedRef<FEntityPrefabToolkit>(AsShared()) });

	// Lets a viewport ask this editor to frame something without needing to see FEntityPrefabToolkit.
	FPrefabEditorFocusRequestColumn FocusRequestColumn;
	
	FocusRequestColumn.OnRequestFocusOnSelection = MakeShared<FPrefabFocusOnSelection>(
		FPrefabFocusOnSelection::CreateSP(this,&FEntityPrefabToolkit::FocusOnSelection));
	FocusRequestColumn.OnRequestFocusOnPoint = MakeShared<FPrefabFocusOnPoint>(
		FPrefabFocusOnPoint::CreateSP(this, &FEntityPrefabToolkit::FocusOnClickedPoint));
	
	DataStorage->AddColumn(WidgetRow, MoveTemp(FocusRequestColumn));
	
	AddRootEntityColumnsToViewportWidgetRow(WidgetRow);
}

void FEntityPrefabToolkit::AddRootEntityColumnsToViewportWidgetRow(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;

	verse::entity* Entity = RootEntity.Get();
	if (!DataStorage || !Entity || !DataStorage->IsRowAvailable(WidgetRow))
	{
		return;
	}

	DataStorage->AddColumn(WidgetRow, FPrefabEditorRootEntityColumn{ .RootEntity = Entity });
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::FindFocusedViewportWidgetRow() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage || !EditorModeManager)
	{
		return InvalidRowHandle;
	}

	const FEditorViewportClient* FocusedViewportClient = EditorModeManager->GetFocusedViewportClient();
	if (!FocusedViewportClient)
	{
		return InvalidRowHandle;
	}

	const TSharedPtr<SEditorViewport> FocusedViewportWidget = FocusedViewportClient->GetEditorViewportWidget();
	if (!FocusedViewportWidget)
	{
		return InvalidRowHandle;
	}

	RowHandle FocusedRow = InvalidRowHandle;
	ForEachViewportWidgetRow([&FocusedViewportWidget, &FocusedRow](ICoreProvider& Storage, RowHandle WidgetRow)
	{
		if (const FViewportEditorViewportColumn* EditorViewportColumn =
				Storage.GetColumn<FViewportEditorViewportColumn>(WidgetRow))
		{
			if (EditorViewportColumn->EditorViewport.Pin() == FocusedViewportWidget)
			{
				FocusedRow = WidgetRow;
				return false;
			}
		}
		return true;
	});

	return FocusedRow;
}

UE::Editor::DataStorage::RowHandle FEntityPrefabToolkit::FindOverlayTargetViewportRow() const
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		return InvalidRowHandle;
	}

	// Prefer the viewport the user is interacting with, as long as it can actually host an overlay.
	const RowHandle FocusedRow = FindFocusedViewportWidgetRow();
	if (DataStorage->GetColumn<FViewportOverlayColumn>(FocusedRow))
	{
		return FocusedRow;
	}

	RowHandle FirstOverlayRow = InvalidRowHandle;
	ForEachViewportWidgetRow([&FirstOverlayRow](ICoreProvider& Storage, RowHandle WidgetRow)
	{
		if (Storage.GetColumn<FViewportOverlayColumn>(WidgetRow))
		{
			FirstOverlayRow = WidgetRow;
			return false;
		}
		
		return true;
	});

	return FirstOverlayRow;
}

UObject* FEntityPrefabToolkit::GetSubobjectEditorContextObject() const
{
	using namespace EntityPrefabToolkitLocals;

	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		auto GetContextFromEntity = [](TNotNull<verse::entity*> Entity) -> UObject*
		{
			UWorld* World = Entity->GetWorld();
			if (ensure(World))
			{
				if (UE::Editor::SceneGraph::IsCardlayoutEnabled())
				{
					TNotNull<ALevelEntity*> LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel);
					AEntityProxyActor* ProxyActor = LevelEntity->GetEntityProxyFromEntity(Entity);
					if (ensure(ProxyActor))
					{
						return ProxyActor;
					}
				}
				else
				{
					return NotNullGet(Entity);
				}
			}
			return nullptr;
		};

		TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
		if (HaveSingleElementSelection(SelectedEntities))
		{
			TNotNull<verse::entity*> Entity = SelectedEntities[0].Get();
			return GetContextFromEntity(Entity);
		}

		TArray<TWeakObjectPtr<verse::component>> SelectedComponents = QuerySelectedComponents();
		verse::entity* CommonEntityParent = nullptr;
		if (ComponentsHaveCommonEntity(SelectedComponents, CommonEntityParent))
		{
			return GetContextFromEntity(CommonEntityParent);
		}

		// Multi selection is not supported, just show an empty details panel
		return nullptr;
	}
	else
	{
		TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();
		if (HaveSingleElementSelection(SelectedEntities))
		{
			return SelectedEntities[0].Get();
		}

		TArray<TWeakObjectPtr<verse::component>> SelectedComponents = QuerySelectedComponents();
		verse::entity* CommonEntityParent = nullptr;
		if (ComponentsHaveCommonEntity(SelectedComponents, CommonEntityParent))
		{
			return CommonEntityParent;
		}

		// Multi selection is not supported, just show an empty details panel
		return nullptr;
	}
}

void FEntityPrefabToolkit::OnSubobjectEditorSelectionChanged(const TArray<TSharedPtr<FSubobjectEditorTreeNode, ESPMode::ThreadSafe>>& SelectedNodes)
{
	UE::Editor::DataStorage::Scope::FPushScopeGuard PushScopeGuard(PrefabEditorScopeRow);

	TArray<UObject*> SelectedObjects;
	using namespace UE::Editor::DataStorage;
	const ICoreProvider* CoreProvider = nullptr;
	for (FSubobjectEditorTreeNodePtrType NodePtr : SelectedNodes)
	{
		const FSubobjectData* NodeData = NodePtr ? NodePtr->GetDataSource() : nullptr;
		if (NodeData)
		{
			auto AsTedsRow = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			auto AsSingleUObject = NodeData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_SingleUObjectContextObject>();
			if (AsTedsRow)
			{
				if (!CoreProvider)
				{
					CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
					check(CoreProvider);
				}
				
				if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(AsTedsRow->GetRow()))
				{
					for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
					{
						const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
						if (UObjectColumn && (CoreProvider->HasColumns<FEntityTag>(Row) || CoreProvider->HasColumns<FEntityComponentTag>(Row)))
						{
							SelectedObjects.Add(UObjectColumn->Object.Get());
						}
					}
				}
			}
			else if (AsSingleUObject)
			{
				SelectedObjects.Add(const_cast<UObject*>(NodeData->GetObject<UObject>()));
			}
		}
	}
	DetailsView->SetObjects(SelectedObjects);
}

bool FEntityPrefabToolkit::SelectionContainsRootEntity() const
{
	const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = QuerySelectedEntities();

	for(TWeakObjectPtr<verse::entity> Entity : SelectedEntities)
	{
		if(Entity.IsValid() && IsRootEntity(Entity.Get()))
		{
			return true;
		}
	}

	return false;
}

void FEntityPrefabToolkit::UpdateGizmoPivotLocation(TConstArrayView<TWeakObjectPtr<verse::entity>> EntitySelection, TConstArrayView<TWeakObjectPtr<verse::component>> ComponentSelection)
{
	FVector PivotLocationToUpdate = FVector::ZeroVector;
	bool bHasTransformComponent = false;
	int32 NumTransforms = 0;
	for (TWeakObjectPtr<const verse::entity> SelectedEntityWeak : EntitySelection)
	{
		if (!SelectedEntityWeak.IsValid())
		{
			continue;
		}
		if (const verse::transform_component* TransComp = SelectedEntityWeak->GetComponentByType<verse::transform_component>())
		{
			PivotLocationToUpdate += TransComp->GetGlobalFTransform().GetTranslation();
			bHasTransformComponent = true;
			++NumTransforms;
		}
	}

	if (IsComponentSelectionValid())
	{
		for (TWeakObjectPtr<const verse::component> SelectedComponentWeak : ComponentSelection)
		{
			if (const verse::transform_component* const TransComp = Cast<const verse::transform_component>(SelectedComponentWeak.Get()))
			{
				PivotLocationToUpdate += TransComp->GetGlobalFTransform().GetTranslation();
				bHasTransformComponent = true;
				++NumTransforms;
			}
		}
	}

	PivotLocationToUpdate /= FMath::Max(NumTransforms, 1);

	// Update the gizmo and mode manager
	GetEditorModeManager().SetPivotLocation(PivotLocationToUpdate, false);
	GetEditorModeManager().SetSelectionHasSceneComponent(bHasTransformComponent);
}

bool FEntityPrefabToolkit::IsRootEntity(verse::entity* InEntity) const
{
	return InEntity && RootEntity.Get() == InEntity;
}

UWorld* FEntityPrefabToolkit::GetWorld() const
{
	return AdvancedPreviewScene.IsValid() ? AdvancedPreviewScene->GetWorld() : nullptr;
}

bool FEntityPrefabToolkit::AreNewGizmosEnabled() const
{
	return EntityPrefabToolkitLocals::CVarUseITFViewportInteractions->GetBool() && EditorModeManager->UsesViewportITF();
}

void FEntityPrefabToolkit::SetupQueries()
{
	using namespace UE::Editor::DataStorage::Queries;
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	
	if(DataStorage && Compatibility)
	{
		// Rebuild the subobject editor tree when selected object requires a sync to world
		// Avoids missed updates when components added
		QueryHandles.Add(DataStorage->RegisterQuery(
		Select(
			TEXT("On Prefab Editor Sync Needed"),
			FObserver::OnAdd<FTypedElementSyncBackToWorldTag>(),
			[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
				{
					bNeedsRefresh = true;
				}
			})
			.Where()
				.All<FEntityTag>()
		 .Compile()));
		
		// Register a query to select an item when the selection column is added to it
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("On Prefab Editor Selection Changed"),
				FObserver::OnAdd<FTypedElementSelectionColumn>(),
				[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
					{
						bSelectionDirty = true;
					}
				})
				.Where()
					.All<FEntityTag>()
 			.Compile()));

		/* Register a query to select nothing if the currently selected item was deleted
		 * This is fired even when we call ClearSelection() to select an entity, but that is fine because the OnAdd observer
		 * is called after this since we first clear the selection, and then add the selection column to the newly selected item
		 */
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("On Prefab Editor Selection Removed"),
				FObserver::OnRemove<FTypedElementSelectionColumn>(),
				[this](IQueryContext& Context, RowHandle RowHandle, const FTypedElementSelectionColumn& SelectionColumn)
				{
					if (GetTEDSSelectionSetName() == SelectionColumn.SelectionSet)
					{
						if (DetailsView)
						{
							// Because our update from selection is deferred, the detail panel update is deferred. However, a
							//  detail panel refresh might be requested and processed before we have a chance to update the
							//  viewed object. In case of undoing a duplication, this results in looking at an invalid entity.
							// So, go ahead and immediately clear the detail panel now, rather than waiting until tick.
							DetailsView->SetObjects(TArray<UObject*>({}));
						}
						bSelectionDirty = true;
					}
				})
			.Compile()));

		// Invalidate the viewport on entity or component addition/removal
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update viewport on Entity add"),
				FObserver::OnAdd<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& , RowHandle , const FTypedElementWorldColumn& WorldColumn )
				{
					if (WorldColumn.World.Get() == AdvancedPreviewScene->GetWorld())
					{
						bNeedsRefresh = true;
					}
				})
			.Where()
				.Any<FEntityTag, FEntityComponentTag>()
			.Compile()));
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update viewport on Entity remove"),
				FObserver::OnRemove<FTypedElementWorldColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle, const FTypedElementWorldColumn& WorldColumn)
				{
					if (WorldColumn.World.Get() == AdvancedPreviewScene->GetWorld())
					{
						bNeedsRefresh = true;
					}
				})
			.Where()
				.Any<FEntityTag, FEntityComponentTag>()
			.Compile()));

		// Archetype components on prefab entities never get FTypedElementWorldColumn (they have no live world),
		// so the world-column observers above never fire for them.  Watch FEntityComponentTag directly so that
		// adding or removing a component on an archetype always triggers a tree rebuild.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update subobject tree on archetype component add"),
				FObserver::OnAdd<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bNeedsRefresh = true;
				})
			.Compile()));

		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update subobject tree on archetype component remove"),
				FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bNeedsRefresh = true;
				})
			.Compile()));
		
		// When a selected component row is deleted (this may happen outside the outliner via Subobjecteditor), fall back to selecting its 
		// owning entity instead of having nothing selected
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Select parent entity when selected component is deleted"),
				FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext& Context, RowHandle ComponentRow, const FTypedElementSelectionColumn& SelectionColumn)
					{
						if (GetTEDSSelectionSetName() != SelectionColumn.SelectionSet)
						{
							return;
						}

						RowHandle EntityRow = Context.GetParentRow(ComponentRow);
						if (!Context.IsRowAssigned(EntityRow))
						{
							return;
						}

						Context.PushCommand([this, EntityRow]()
							{
								if (Compatibility::FTypedElementColumn* TypedElementCol =
									DataStorage->GetColumn<Compatibility::FTypedElementColumn>(EntityRow))
								{
									if (TypedElementCol->Handle)
									{
										// Select the parent row
										SelectEntities(MakeArrayView(&TypedElementCol->Handle, 1), ESelectionType::Replace);
									}
								}
							});
					})
			.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
			.Compile()));

		// Rebuild the filters after the verse class hierarchy is rebuilt. When Verse is recompiled it clears and adds back the class type info rows
		// from the Type Info Factory. We have to run after the hierarchy columns are added since if we just focus on the verse type info being 
		// re-added, it will run before the hierarchy is created and component will have no children.
		QueryHandles.Add(DataStorage->RegisterQuery(
			Select(
				TEXT("Update component filters on Built Class Hierarchy"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage->GetQueryTickGroupName(EQueryTickGroups::Default))
					.MakeActivatable(UE::Editor::DataStorage::TypeInfo::PostClassSetupActionName),
				[this](IQueryContext& Context, RowHandle, const FTypedElementClassTypeInfoColumn& ClassTypeColumn)
				{
					if (const UClass* ClassTypeInfo = ClassTypeColumn.TypeInfo.Get(); ClassTypeInfo->IsChildOf(verse::component::StaticClass()))
					{
						bRebuildFilters = true;
					}
				})
			.Where()
				.Any<FVerseTypeInfoTag>()
			.Compile()));
	}
	else
	{
		// If we can't register observers to update our viewports, use the world callbacks for the proxy actors
		OnActorSpawnedHandle = AdvancedPreviewScene->GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateSPLambda(this, [this](AActor*) { InvalidateViewport(); }));
		OnActorDestroyedHandle = AdvancedPreviewScene->GetWorld()->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateSPLambda(this, [this](AActor*) { InvalidateViewport(); }));
	}
}

void FEntityPrefabToolkit::ShutdownQueries()
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage)
	{
		// We probably didn't have TEDS enabled.
		ensure(QueryHandles.IsEmpty());
		return;
	}

	for (QueryHandle Handle : QueryHandles)
	{
		DataStorage->UnregisterQuery(Handle);
	}
	DataStorage->UnregisterQuery(PrefabColumnQueryHandle);
	DataStorage->UnregisterQuery(AlertColumnsQueryHandle);
	QueryHandles.Reset();
}

void FEntityPrefabToolkit::CreateFilters(TArray<TSharedPtr<UE::Editor::DataStorage::FTedsFilter>>& OutArray)
{
	if (DataStorage)
	{
		using namespace UE::Editor::DataStorage::Queries;

		TSharedRef<FFilterCategory> NativeFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("NativeComponentFilters", "Native Components"), LOCTEXT("NativeComponentsFiltersTooltip", "Filter by native component types"));
		TSharedRef<FFilterCategory> CustomFiltersCategory = MakeShared<FFilterCategory>(LOCTEXT("CustomComponentFilters", "Custom Components"), LOCTEXT("CustomComponentsFiltersTooltip", "Filter by custom component types"));

		RowHandle ComponentClassRow = DataStorage->LookupMappedRow(UE::Editor::DataStorage::TypeInfo::TypeMappingDomain, FMapKey(verse::component::StaticClass()));
		FHierarchyHandle ClassHierarchyHandle = DataStorage->FindHierarchyByName(TEXT("ClassHierarchy"));

		if (DataStorage->IsRowAvailable(ComponentClassRow) && DataStorage->IsValidHierarchyHandle(ClassHierarchyHandle))
		{
			auto CreateFilter = [&OutArray, &NativeFiltersCategory, &CustomFiltersCategory](const ICoreProvider& Context, RowHandle, RowHandle TargetRow)
				{
					if (const FTypedElementClassTypeInfoColumn* ClassTypeInfoColumn = Context.GetColumn<FTypedElementClassTypeInfoColumn>(TargetRow))
					{
						if (const UClass* ClassTypeInfo = ClassTypeInfoColumn->TypeInfo.Get())
						{
							// Return if the class type is the base component itself (filter by 'has a component' is not very useful)
							if (ClassTypeInfo == verse::component::StaticClass())
							{
								return;
							}
					
							if (const TSubclassOf<verse::component> VerseSubclass = const_cast<UClass*>(ClassTypeInfo))
							{
								// Return if the component is an asset child (mesh, particle, sound, etc.) These will congest the filters list
								if (FAssetComponentHelpers::IsAssetComponentChildClass(VerseSubclass))
								{
									return;
								}

								const FString VersePathDomain = VerseSubclass->GetVersePath().GetVerseDomain();
								TSharedPtr<FFilterCategory>	FilterCategory = EntityPrefabToolkitLocals::EpicInternalPrefixes.Contains(VersePathDomain) ? NativeFiltersCategory : CustomFiltersCategory;
						
								OutArray.Add(MakeShared<FTedsFilter>(
									ClassTypeInfo->GetFName(), 
									ClassTypeInfo->GetDisplayNameText(),
									FText::Format(LOCTEXT("ComponentFilterToolTip", "Filters for Entities and Prefabs with the component '{0}'"), ClassTypeInfo->GetDisplayNameText()),
									FName(),
									FilterCategory,
									[VerseSubclass](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& Column)
										{
											if(UObject* Object = Column.Object.Get(); Object != nullptr && VerseSubclass != nullptr)
											{
												// If the row is an entity/prefab and contains the component
												if (const verse::entity* Entity = Cast<verse::entity>(Object))
												{
													return Entity->HasComponentOfType(VerseSubclass);
												}
												// If the row is a component and is the type specified return true, but if none of the above, return false
												return Object->IsA(VerseSubclass);
											}
											return false;
										}));
							}
						}
					}
				};
			DataStorage->WalkDepthFirst(ClassHierarchyHandle, ComponentClassRow, CreateFilter);
		}

		// Common 'Other Filters' 
		OutArray.Add(MakeShared<FTedsFilter>(
			"Prefab", 
			LOCTEXT("PrefabFilterDisplayName", "Prefab"), 
			LOCTEXT("PrefabFilterToolTip", "Filters for Prefabs"), 
			FName(), 
			nullptr,
			PrefabColumnQueryHandle));
		OutArray.Add(MakeShared<FTedsFilter>(
			"AlertFilter", 
			LOCTEXT("AlertFilterDisplayName", "Has Alert"), 
			LOCTEXT("AlertFilterTooltip", "Filters for entities with an alert"), 
			FName(),
			nullptr,
			AlertColumnsQueryHandle));
	}
}

// This should be called after anything that requires a viewport redraw, including hitproxy redraws.
void FEntityPrefabToolkit::InvalidateViewport()
{
	bNeedsRefresh = true;
}

void FEntityPrefabToolkit::OnComponentsEdited()
{
	bNeedsRefresh = true;
}

void FEntityPrefabToolkit::PostUndo(bool bSuccess)
{
	FSelfRegisteringEditorUndoClient::PostUndo(bSuccess);

	bSelectionDirty = true;
}

void FEntityPrefabToolkit::PostRedo(bool bSuccess)
{
	FSelfRegisteringEditorUndoClient::PostRedo(bSuccess);

	bSelectionDirty = true;
}

FText FEntityPrefabToolkit::GetTabSuffix() const
{
	bool bDirtyState = false;
	TArray<TWeakObjectPtr<verse::entity>> SelectedEntites = QuerySelectedEntities();

	for(TWeakObjectPtr<verse::entity> SelectedEntity : SelectedEntites)
	{
		bDirtyState |= SelectedEntity.IsValid() && SelectedEntity->GetOutermost()->IsDirty();
	}

	return bDirtyState ? LOCTEXT("TabSuffixAsterix", "*") : FBaseAssetToolkit::GetTabSuffix();
}

FName FEntityPrefabToolkit::GetToolkitFName() const
{
	return TEXT("EntityPrefabToolkit");
}

void FEntityPrefabToolkit::SetEditingObject(UObject* InObject)
{
	// Override the default as we want to do our own selection of the details panel
}

#undef LOCTEXT_NAMESPACE