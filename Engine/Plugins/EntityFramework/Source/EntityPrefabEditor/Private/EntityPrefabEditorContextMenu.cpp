// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabEditorContextMenu.h"

#include "Editor.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EditorViewportCommands.h"
#include "EntityPrefabToolkit.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "Columns/EntityIdentificationColumns.h"
#include "EditorModeManager.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "EntityContextMenu.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "ScopedTransaction.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SEntityPrefabViewport.h"
#include "Styling/SlateIconFinder.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Widgets/SWidget.h"

#define LOCTEXT_NAMESPACE "EntityPrefabEditorContextMenu"

void FEntityPrefabEditorContextMenu::SummonMenuInViewport(TSharedRef<FEntityPrefabToolkit> Toolkit, 
	TSharedPtr<UEntityPrefabEditorMenuContext::FViewportClickInformation> ClickInfo)
{
	RegisterMenuIfNeeded();

	// Wrap the data we have into a context object to give to the menu
	UEntityPrefabEditorMenuContext* ContextObject = NewObject<UEntityPrefabEditorMenuContext>();
	ContextObject->Toolkit = Toolkit;
	ContextObject->ClickInfo = ClickInfo;
	FToolMenuContext Context(Toolkit->GetToolkitCommands(), TSharedPtr<FExtender>(), ContextObject);

	// The viewport widget carries its editing scope as slate metadata
	TSharedPtr<SEditorViewport> ViewportWidget;
	if (ClickInfo)
	{
		if (const FEditorViewportClient* ViewportClient = static_cast<FEditorViewportClient*>(ClickInfo->GetViewportClient()))
		{
			ViewportWidget = ViewportClient->GetEditorViewportWidget();
		}
	}

	UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::InvalidRowHandle;
	if (ViewportWidget.IsValid())
	{
		EditingScopeRow = UE::Editor::DataStorage::GetWidgetScopeRow(*ViewportWidget);
	}

	// Publish it while the menu is generated so the Add Entity extension can resolve it
	UE::Editor::DataStorage::Scope::FPushScopeGuard ScopeGuard(EditingScopeRow, UE::Editor::DataStorage::Scope::EPushScope::OnlyIfValid);

	// Create the menu
	UToolMenu* Menu = UToolMenus::Get()->GenerateMenu(GetContextMenuName(), Context);
	TSharedPtr<SWidget> MenuWidget = UToolMenus::Get()->GenerateWidget(Menu);
	MenuWidget->AddMetadata<FTagMetaData>(MakeShared<FTagMetaData>(GetContextMenuName()));

	// Show the menu
	if (MenuWidget.IsValid() && ViewportWidget.IsValid())
	{
		const FVector2d MouseCursorLocation = FSlateApplication::Get().GetCursorPos();

		FSlateApplication::Get().PushMenu(
			ViewportWidget.ToSharedRef(),
			FWidgetPath(),
			MenuWidget.ToSharedRef(),
			MouseCursorLocation,
			FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
	}
}

void FEntityPrefabEditorContextMenu::RegisterMenuIfNeeded()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (ToolMenus->IsMenuRegistered(GetContextMenuName()))
	{
		return;
	}

	UToolMenu* NewMenu = ToolMenus->RegisterMenu(GetContextMenuName(), NAME_None);
	NewMenu->AddDynamicSection("EntityContextMenuDynamic", FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
	{
		UEntityPrefabEditorMenuContext* ContextObject = InMenu->FindContext<UEntityPrefabEditorMenuContext>();
		if (!ContextObject)
		{
			return;
		}

		TWeakPtr<FEntityPrefabToolkit> ToolkitWeak = ContextObject->Toolkit;
		TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin();
		if (!Toolkit)
		{
			return;
		}

		const TArray<TWeakObjectPtr<verse::entity>> Selection = Toolkit->QuerySelectedEntities();
		const bool bIsEditingEnabled = Toolkit->IsEditingEnabled();

		// Entity section
		FToolMenuSection& EntitySection = InMenu->AddSection("Entity", LOCTEXT("EntitySectionHeader", "Entity"));

		// Currently we handle the addition of entities to a single selected item or to none (in which case we pick root).
		// Read-only prefabs (e.g. a cooked prefab opened for viewing) can't have entities added at all
		if (bIsEditingEnabled && Selection.Num() < 2)
		{
			// Snapshot the ambient scope now; the submenu is built on hover, after the scope push has unwound
			const UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();

			EntitySection.AddSubMenu(
				"AddEntityMenu",
				LOCTEXT("AddEntityMenu_Title", "Add Entity"),
				LOCTEXT("AddEntityMenu_Tooltip", "Add a new child owned entity to the selected entity,"),
				FNewToolMenuDelegate::CreateLambda(
					[ToolkitWeak, EditingScopeRow](UToolMenu* InMenu)
					{
						if(const TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin())
						{
							const TArray<TWeakObjectPtr<verse::entity>> Selection = Toolkit->QuerySelectedEntities();
							verse::entity* OwningEntityToUse = (Selection.Num() == 1 && Selection[0].IsValid()) ? Selection[0].Get() : Toolkit->GetRootEntity();
							if (ensure(OwningEntityToUse))
							{
								UE::SceneGraphEditorUIUtil::FillAddEntityMenu(InMenu, OwningEntityToUse,
									[ToolkitWeak, OwningEntityToUse](verse::entity* NewEntity)
								{
									if (const TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin())
									{
										Toolkit->ExpandWithParentsInOutliner(OwningEntityToUse);
										if (NewEntity)
										{
											Toolkit->SelectEntity(NewEntity, FEntityPrefabToolkit::ESelectionType::Replace);
										}
									}
								}, EditingScopeRow);
							}
						}
					}),
				false,
				FSlateIconFinder::FindIconForClass(verse::entity::StaticClass()),
				true, // bShouldCloseWindowAfterMenuSelection
				TEXT("AddEntity"));
		}

		// The SceneGraphUtil functions want an ArrayView of const TNotNull<verse::entity*>, and we are provided with an array of TWeakObjectPtr<verse::entity>
		// This will extract the valid pointers and also build a sidecar array to keep them alive for the SceneGraphUtil functions
		auto BuildView = [](const TArray<TWeakObjectPtr<verse::entity>>& SelectionWeakObjs,
			TArray<TNotNull<verse::entity*>>& OutSelectedEntities,
			TArray<TStrongObjectPtr<verse::entity>>& OutKeepAlive)
		{
			for (TWeakObjectPtr<verse::entity> SelectedEntity : SelectionWeakObjs)
			{
				if (TStrongObjectPtr<verse::entity> PinnedEntity = SelectedEntity.Pin())
				{
					OutSelectedEntities.Add(TNotNull<verse::entity*>(PinnedEntity.Get()));
					OutKeepAlive.Add(MoveTemp(PinnedEntity));
				}
			}
		};

		if (bIsEditingEnabled && !Selection.IsEmpty())
		{
			EntitySection.AddMenuEntry(
				"SaveAsPrefab",
				LOCTEXT("SaveAsPrefab_Title", "Save As Prefab..."),
				LOCTEXT("SaveAsPrefab_Tooltip", "Create a reusable prefab asset that contains the selected entities."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([Selection, BuildView]()
						{
							TArray<TNotNull<verse::entity*>> SelectedEntities;
							TArray<TStrongObjectPtr<verse::entity>> KeepAlive;
							BuildView(Selection, SelectedEntities, KeepAlive);

							UE::SceneGraphEditorUtil::CreatePrefabFromEntities_UIAction(SelectedEntities);
						}),
					FCanExecuteAction::CreateLambda([Selection, BuildView]()
						{
							TArray<TNotNull<verse::entity*>> SelectedEntities;
							TArray<TStrongObjectPtr<verse::entity>> KeepAlive;
							BuildView(Selection, SelectedEntities, KeepAlive);

							return UE::SceneGraphUtil::CanCreatePrefabFromEntities(SelectedEntities);
						}),
					FIsActionChecked(),
					FIsActionButtonVisible()
				),
				EUserInterfaceActionType::Button,
				TEXT("EntityPrefabEditorContextMenu_SaveAsPrefab"));
		}

		const bool bAnyEntityHasChildren = Selection.ContainsByPredicate([](const TWeakObjectPtr<verse::entity>& Entity)
			{
				return Entity.IsValid() && Entity->HasEntities();
			});
		if (bAnyEntityHasChildren)
		{
			EntitySection.AddSubMenu(
				"SelectSubMenu",
				LOCTEXT("SelectSubMenu_Title", "Select"),
				LOCTEXT("SelectSubMenu_Tooltip", "Select the contents of the current selection"),
				FNewToolMenuDelegate::CreateLambda([ToolkitWeak](UToolMenu* InSubMenu)
				{
					FToolMenuSection& SubSection = InSubMenu->AddSection("Section");
					
					SubSection.AddMenuEntry(
						"SelectImmediateChildren",
						LOCTEXT("SelectImmediateChildren_Title", "Immediate Children"),
						LOCTEXT("SelectImmediateChildren_Tooltip", "Select all immediate children of the current selection"),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("LevelEditor.SelectImmediateChildren")),
						FExecuteAction::CreateLambda([ToolkitWeak]()
						{
							if (const TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin())
							{
								Toolkit->SelectDescendants(/*bImmediateChildrenOnly*/ true);
							}
						}));
					SubSection.AddMenuEntry(
						"SelectAllDescendants",
						LOCTEXT("SelectAllDescendants_Title", "All Descendants"),
						LOCTEXT("SelectAllDescendants_Tooltip", "Select all descendants of the current selection"),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("LevelEditor.SelectAllDescendants")),
						FExecuteAction::CreateLambda([ToolkitWeak]()
						{
							if (const TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin())
							{
								Toolkit->SelectDescendants(/*bImmediateChildrenOnly*/ false);
							}
						}));
				}),
				false,
				FSlateIcon());
		}
		
		// Add shared entity context menu items for single entity selection
		if (bIsEditingEnabled && Selection.Num() == 1 && Selection[0].IsValid())
		{
			FEntityContextMenu::FillEntityContextMenu(EntitySection, TNotNull<verse::entity*>(Selection[0].Get()));
		}

		if (bIsEditingEnabled && Selection.Num() > 1)
		{
			EntitySection.AddMenuEntry(
				"GroupEntities",
				LOCTEXT("GroupEntities_Title", "Group Under New Entity"),
				LOCTEXT("GroupEntities_Tooltip", "Create a new entity and make it the parent of the selected entities."),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([Selection, BuildView, ToolkitWeak]()
						{
							TArray<TNotNull<verse::entity*>> SelectedEntities;
							TArray<TStrongObjectPtr<verse::entity>> KeepAlive;
							BuildView(Selection, SelectedEntities, KeepAlive);

							if (verse::entity* GroupEntity = UE::SceneGraphUtil::GroupEntities(SelectedEntities))
							{
								if (const TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin())
								{
									Toolkit->SelectEntity(GroupEntity);
								}
							}
						}),
					FCanExecuteAction::CreateLambda([Selection, BuildView]()
						{
							TArray<TNotNull<verse::entity*>> SelectedEntities;
							TArray<TStrongObjectPtr<verse::entity>> KeepAlive;
							BuildView(Selection, SelectedEntities, KeepAlive);

							return UE::SceneGraphUtil::CanGroupEntities(SelectedEntities);
						}),
					FIsActionChecked(),
					FIsActionButtonVisible()
				),
				EUserInterfaceActionType::Button,
				TEXT("EntityContextMenu_GroupEntities"));
		}
		
		if (bIsEditingEnabled)
		{
			TArray<TNotNull<verse::entity*>> EntityArray;
			EntityArray.Reserve(Selection.Num());
			for (const TWeakObjectPtr<verse::entity>& EntityPtr : Selection)
			{
				if (verse::entity* Entity = EntityPtr.Get())
				{
					EntityArray.Add(Entity);
				}
			}
			UE::SceneGraphEditorUIUtil::AddEntityOverrideOperationsMenuOptions(EntitySection, EntityArray);
			UE::SceneGraphEditorUIUtil::AddReplaceEntitySubMenu(EntitySection, EntityArray);
		}

		// Attach To (available for any number of selected entities)
		if (bIsEditingEnabled)
		{
			TArray<TNotNull<verse::entity*>> SelectedEntities;
			// Don't really need the KeepAlive since the helper actually holds on to weak pointers for the submenu, despite
			//  taking a non-null array as input. But might as well use the helper to get the view.
			TArray<TStrongObjectPtr<verse::entity>> KeepAlive;
			BuildView(Selection, SelectedEntities, KeepAlive);

			if (!SelectedEntities.IsEmpty())
			{
				UE::SceneGraphEditorUIUtil::AddAttachToEntitySubMenu(EntitySection, SelectedEntities, Toolkit->GetEditorModeManager().AsWeak());
			}
		}

		// Component context menu options: live components alone show Delete, removed-component ghosts alone enable Restore. Mixed
		// selections suppress both actions because the target row type is ambiguous
		const TArray<TWeakObjectPtr<verse::component>> ComponentSelection = Toolkit->QuerySelectedComponents();
		const TArray<UE::Editor::DataStorage::RowHandle> RemovedComponents = Toolkit->QuerySelectedRemovedComponents();
		const TArray<UE::Editor::DataStorage::RowHandle> RemovedEntities = Toolkit->QuerySelectedRemovedEntities();

		const bool bHasLiveComponentSelected = !ComponentSelection.IsEmpty() && RemovedComponents.IsEmpty() && RemovedEntities.IsEmpty();
		const bool bHasRestorableRemovedComponents = !RemovedComponents.IsEmpty() && RemovedEntities.IsEmpty();

		if (bHasLiveComponentSelected || bHasRestorableRemovedComponents)
		{
			FToolMenuSection& ComponentSection = InMenu->AddSection("Component", LOCTEXT("ComponentSectionHeader", "Component"));

			if (bIsEditingEnabled && ComponentSelection.Num() == 1 && ComponentSelection[0].IsValid())
			{
				FEntityContextMenu::FillComponentContextMenu(ComponentSection, TNotNull<verse::component*>(ComponentSelection[0].Get()));
			}

			if (bIsEditingEnabled && bHasLiveComponentSelected)
			{
				ComponentSection.AddMenuEntry(
					TEXT("DeleteComponent"),
					LOCTEXT("DeleteComponent_Label", "Delete Component"),
					LOCTEXT("DeleteComponent_Tooltip", "Remove the selected component(s) from their parent entities."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([ComponentSelection]()
					{
						const FScopedTransaction Transaction(LOCTEXT("DeleteComponentTransaction", "Delete component"));
						for (const TWeakObjectPtr<verse::component>& ComponentPtr : ComponentSelection)
						{
							verse::component* Component = ComponentPtr.Get();
							if (!Component)
							{
								continue;
							}
							verse::entity* Entity = Component->GetEntityChecked();
							Entity->Modify();
							UE::SceneGraphAPI::DestroyComponent(Entity, Component);
						}
					})));
			}
			else if (bIsEditingEnabled && bHasRestorableRemovedComponents)
			{
				ComponentSection.AddMenuEntry(
					TEXT("RestoreDeletedComponent"),
					LOCTEXT("RestoreDeletedComponent_Label", "Restore Deleted Component"),
					LOCTEXT("RestoreDeletedComponent_Tooltip",
						"Re-add the component to the prefab instance, restoring it from the prefab class."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([RemovedComponents, ToolkitWeak]()
					{
						using namespace UE::Editor::DataStorage;

						const TSharedPtr<FEntityPrefabToolkit> Toolkit = ToolkitWeak.Pin();
						ICoreProvider* Storage = Toolkit ? Toolkit->GetDataStorage() : nullptr;
						if (!Storage)
						{
							return;
						}

						const FHierarchyHandle Hierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
						if (!Storage->IsValidHierarchyHandle(Hierarchy))
						{
							return;
						}

						const FScopedTransaction Transaction(LOCTEXT("RestoreDeletedComponentTransaction", "Restore component"));
						for (RowHandle Row : RemovedComponents)
						{
							const FPrefabRemovedComponentColumn* ClassCol = Storage->GetColumn<FPrefabRemovedComponentColumn>(Row);
							UClass* ComponentClass = ClassCol ? ClassCol->RemovedComponentClass.Get() : nullptr;
							if (!ComponentClass)
							{
								continue;
							}

							const RowHandle ParentRow = Storage->GetParentRow(Hierarchy, Row);
							const FTypedElementUObjectColumn* ParentObj = Storage->GetColumn<FTypedElementUObjectColumn>(ParentRow);
							verse::entity* Entity = ParentObj ? Cast<verse::entity>(ParentObj->Object.Get()) : nullptr;
							if (!Entity)
							{
								continue;
							}

							Entity->Modify();
							UE::SceneGraphAPI::CreateComponent(Entity, ComponentClass);
						}
					})));
			}
		}

		// General (browse/copy/paste/delete) section
		if (!Selection.IsEmpty())
		{
			FToolMenuSection& Section = InMenu->AddSection("General", LOCTEXT("GeneralSectionHeader", "General"));

			const TArray<UEntityPrefab*> SelectedPrefabs = Toolkit->QuerySelectedPrefabAssets();
			if (!SelectedPrefabs.IsEmpty())
			{
				Section.AddMenuEntry(
					TEXT("BrowseToAsset"),
					FText::Format(LOCTEXT("BrowseToAsset_Title", "Browse to {Count}|plural(one=Asset,other=Assets)"), SelectedPrefabs.Num()),
					FText::Format(LOCTEXT("BrowseToAsset_Tooltip", "Selects {Count}|plural(one=the asset,other=the assets) in the Content Browser."),
						SelectedPrefabs.Num()),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.BrowseContent"),
					FUIAction(FExecuteAction::CreateLambda([ToolkitWeak]()
					{
						if (const TSharedPtr<FEntityPrefabToolkit> PinnedToolkit = ToolkitWeak.Pin())
						{
							TArray<UEntityPrefab*> Prefabs = PinnedToolkit->QuerySelectedPrefabAssets();
							TArray<UObject*> AssetsToSync(Prefabs);
							GEditor->SyncBrowserToObjects(AssetsToSync);
						}
					}))
				);
			}

			Section.AddMenuEntry(FGenericCommands::Get().Delete, /*InLabelOverride*/ TAttribute<FText>(), /*InToolTipOverride*/ TAttribute<FText>(), /*InIconOverride*/ TAttribute<FSlateIcon>()
				, /*InTutorialHighlightName*/ TEXT("Delete"));
			Section.AddMenuEntry(FGenericCommands::Get().Copy, /*InLabelOverride*/ TAttribute<FText>(), /*InToolTipOverride*/ TAttribute<FText>(), /*InIconOverride*/ TAttribute<FSlateIcon>()
				, /*InTutorialHighlightName*/ TEXT("Copy"));
			Section.AddMenuEntry(FGenericCommands::Get().Paste, /*InLabelOverride*/ TAttribute<FText>(), /*InToolTipOverride*/ TAttribute<FText>(), /*InIconOverride*/ TAttribute<FSlateIcon>()
				, /*InTutorialHighlightName*/ TEXT("Paste"));
			Section.AddMenuEntry(FGenericCommands::Get().Duplicate, /*InLabelOverride*/ TAttribute<FText>(), /*InToolTipOverride*/ TAttribute<FText>(), /*InIconOverride*/ TAttribute<FSlateIcon>()
				, /*InTutorialHighlightName*/ TEXT("Duplicate"));
			Section.AddMenuEntry(FGenericCommands::Get().Rename, /*InLabelOverride*/ TAttribute<FText>(), /*InToolTipOverride*/ TAttribute<FText>(), /*InIconOverride*/ TAttribute<FSlateIcon>()
				, /*InTutorialHighlightName*/ TEXT("Rename"));
		}

		// View section
		{
			FToolMenuSection& Section = InMenu->AddSection("View", LOCTEXT("ViewSectionHeader", "View"));

			// The "focus to selection" option is visible even when we don't have a selection, because in that case
			// it focuses the whole prefab.
			Section.AddMenuEntry(FEditorViewportCommands::Get().FocusViewportToSelection,
				TAttribute<FText>(),
				TAttribute<FText>(),
				// The icon happens to have a different name than command, so it needs to be specified
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FrameActor"));

			if (ContextObject->ClickInfo)
			{
				// The "Go Here" action requires us to pass in the focus location. The level editor actually does this
				// differently- while it initially seems to set things up for doing what we do here by setting up a
				// GoHereAction inside LevelEditorContextMenu, it never actually passes in that action, instead just
				// using the default behavior of raycasting the last mouse position again in the callback...
				Section.AddMenuEntry(
					TEXT("GoHere"),
					LOCTEXT("GoHereActionLabel", "Go Here"),
					LOCTEXT("GoHereActionTooltip", "Focuses viewport to mouse location."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Actors.GoHere"),
					FUIAction(
						FExecuteAction::CreateWeakLambda(ContextObject, [ContextObject]() {
							if (ContextObject->ClickInfo && ContextObject->ClickInfo->HitProxyElement)
							{
								UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
								if (TTypedElement<ITypedElementWorldInterface> WorldInterface = Registry->GetElement<ITypedElementWorldInterface>(ContextObject->ClickInfo->HitProxyElement))
								{
									FBoxSphereBounds Bounds;
									if (WorldInterface.GetBounds(Bounds))
									{
										static_cast<FEditorViewportClient*>(ContextObject->ClickInfo->GetViewportClient())->FocusViewportOnBox(Bounds.GetBox());
										return;
									}
								}
							}

							const TSharedPtr<FEntityPrefabToolkit> Toolkit = ContextObject->Toolkit.Pin();
							if (Toolkit && ContextObject->ClickInfo)
							{
								Toolkit->FocusOnClickedPoint(static_cast<FEditorViewportClient*>(ContextObject->ClickInfo->GetViewportClient()), ContextObject->ClickInfo->GetOrigin());
							}
						})
					));
				}
			}
		}
	));
}

FName FEntityPrefabEditorContextMenu::GetContextMenuName()
{
	static const FName PrefabEditorContextMenu(TEXT("EntityPrefabEditor.ContextMenu"));
	return PrefabEditorContextMenu;
}


#undef LOCTEXT_NAMESPACE