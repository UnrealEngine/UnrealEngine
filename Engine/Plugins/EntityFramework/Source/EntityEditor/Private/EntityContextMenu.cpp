// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityContextMenu.h"

#include "Entity.h"
#include "EntityProxyActor.h"
#include "EntityTypeRegistry.h"
#include "EntityStreamingSubsystem.h"
#include "ISceneOutliner.h"
#include "LevelEditorMenuContext.h"
#include "LevelEntity.h"
#include "SSceneOutliner.h"
#include "TedsOutlinerHelpers.h"
#include "TedsOutlinerItem.h"
#include "TedsOutlinerMode.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "EntityTypedElementSupport.h"
#include "ISolarisEditorModule.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "SolarisEditorStyle.h"
#include "EntityPrefab.h"
#include "SVerseClassCombo.h"
#include "Columns/TedsOutlinerColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "LevelEditor.h"
#include "EditorModeManager.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/Paths.h"
#include "StreamingComponent.h"

#define LOCTEXT_NAMESPACE "EntityContextMenu"

TAutoConsoleVariable<bool> CVarShowLogOverridesContextMenu(
	TEXT("EntityEditor.ShowLogOverridesCommand"),
	true,
	TEXT("When true, shows the 'Log Overrides' entry in entity and component context menus."));

namespace EntityContextMenuLocals
{
	// Creates a callback to call after creating an entity via the "Add Entity" submenu.
	//  Specifically, it gets the outliner and teds handle needed for expanding the parent
	//  and the parent chain upwards.
	TFunction<void(verse::entity* CreatedEntity)> CreatePostAddEntityCallback(UToolMenu* InMenu, verse::entity* SelectedEntity)
	{
		// We will create a callback that expands the parent entity in the outliner.

		using namespace UE::Editor::DataStorage;

		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!ensure(Compatibility && Storage && SelectedEntity))
		{
			return nullptr;
		}

		RowHandle Row = Compatibility->FindRowWithCompatibleObject(SelectedEntity);
		if (!ensure(Row != InvalidRowHandle))
		{
			return nullptr;
		}

		ULevelEditorContextMenuContext* LevelEditorContext = InMenu->Context.FindContext<ULevelEditorContextMenuContext>();
		ILevelEditor* LevelEditor = LevelEditorContext ? LevelEditorContext->LevelEditor.Pin().Get() : nullptr;
		if (!LevelEditor)
		{
			return nullptr;
		}

		TSharedPtr<ISceneOutliner> Outliner = LevelEditor->GetMostRecentlyUsedSceneOutliner();
		if (!Outliner)
		{
			return nullptr;
		}

		UTypedElementSelectionSet* SelectionSet = LevelEditor->GetEditorModeManager().GetEditorSelectionSet();
		TWeakObjectPtr<UTypedElementSelectionSet> SelectionSetWeak(SelectionSet);

		return [OutlinerWeak = Outliner.ToWeakPtr(), Row, Storage, SelectionSetWeak](verse::entity* NewEntity)
		{
			if (TSharedPtr<ISceneOutliner> Outliner = OutlinerWeak.Pin())
			{
				int32 SanityCheckCount = 0;
				constexpr int32 SANITY_CHECK_LIMIT = 1000;

				FSceneOutlinerTreeItemPtr TreeItem = UE::Editor::Outliner::Helpers::GetTreeItemFromRowHandle(Storage, Outliner.ToSharedRef(), Row);
				while (TreeItem && ensure(SanityCheckCount++ < SANITY_CHECK_LIMIT))
				{
					Outliner->SetItemExpansion(TreeItem, true);
					TreeItem = TreeItem->GetParent();
				}
			}

			// Select the newly created entity 
			if (NewEntity)
			{
				if (UTypedElementSelectionSet* SelectionSet = SelectionSetWeak.Get())
				{
					FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(NewEntity, /*bAllowCreate=*/ true);
					if (Handle.IsSet())
					{
						SelectionSet->SetSelection(MakeArrayView(&Handle, 1), FTypedElementSelectionOptions());
					}
				}
			}
		};
	}
}

bool FEntityContextMenu::IsLogOverridesEnabled()
{
	return CVarShowLogOverridesContextMenu.GetValueOnAnyThread();
}

void FEntityContextMenu::RegisterContextMenu()
{
	// Register a scope so we can unregister our extensions on shutdown
	FToolMenuOwnerScoped OwnerScoped(this);
	
	// Register the extension in both the actor context menu and the element context menu so that it shows up both when going through
	// proxy actors and through entities directly.
	if(UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.ActorContextMenu"))
	{
		Menu->AddDynamicSection("EntityContextMenuDynamic", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* InMenu)
		{
			FillMenu(InMenu);
		}));
	}
	if(UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.ElementContextMenu"))
	{
		Menu->AddDynamicSection("EntityContextMenuDynamic", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* InMenu)
		{
			FillMenu(InMenu);
		}));
	}
	// The outliner falls back to this menu when nothing is selected (empty space, or the world row when it does not select the level entity)
	if(UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.SceneOutlinerContextMenu"))
	{
		Menu->AddDynamicSection("EntityContextMenuDynamic", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* InMenu)
		{
			FillEmptySelectionMenu(InMenu);
		}));
	}

}

void FEntityContextMenu::UnregisterContextMenu()
{
	// Remove all entries we added
	UToolMenus::UnregisterOwner(this);
}

void FEntityContextMenu::FillEntityContextMenu(FToolMenuSection& InSection, TNotNull<verse::entity*> InEntity)
{
	bool bEntityCanStoredOwnedEntitiesAsExternal = false;

	if (UE::EntityPackage::IsOneFilePerEntityEnabled())
	{
		if (InEntity->IsTemplate())
		{
			bEntityCanStoredOwnedEntitiesAsExternal = UE::EntityPackage::IsOneFilePerPrefabEntityEnabled();
		}
		else
		{
			bEntityCanStoredOwnedEntitiesAsExternal = InEntity->IsRootEntity() || UE::EntityPackage::IsOneFilePerEntityEnabledOnAllInstances();
		}
	}

	if (bEntityCanStoredOwnedEntitiesAsExternal)
	{
		InSection.AddDynamicEntry(
			"SaveOwnedAsExternalFiles",
			FNewToolMenuSectionDelegate::CreateLambda(
				[InEntity](FToolMenuSection& InSection)
				{
					InSection.AddMenuEntry(
					"SetOwnedEntitiesPackagingMode",
					InEntity->GetSaveOwnedEntitiesAsExternalFiles() ? 
						LOCTEXT("SaveOwnedAsInternalFiles_Title", "Save Entities As Internal Files") : 
						LOCTEXT("SaveOwnedAsExternalFiles_Title", "Save Entities As External Files"),
					InEntity->GetSaveOwnedEntitiesAsExternalFiles() ? 
						LOCTEXT("SaveOwnedAsInternalFiles_Tooltip", "Entities will be saved as internal files.") : 
						LOCTEXT("SaveOwnedAsExternalFiles_Tooltip", "Entities will be saved as external files."), 
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([InEntity]()
						{
							UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(InEntity, !InEntity->GetSaveOwnedEntitiesAsExternalFiles());
						}),
						FCanExecuteAction::CreateLambda([InEntity]()
						{
							return true;
						}),
						FIsActionChecked::CreateLambda([InEntity]()
						{
							return InEntity->GetSaveOwnedEntitiesAsExternalFiles();
						})
					),
					EUserInterfaceActionType::Button,
					TEXT("EntityContextMenu_SaveOwnedAsExternalFiles"));
				}));
	}

	if (IsLogOverridesEnabled())
	{
		InSection.AddDynamicEntry(
		"LogOverrides",
		FNewToolMenuSectionDelegate::CreateLambda(
			[InEntity](FToolMenuSection& DynamicSection)
			{
				DynamicSection.AddMenuEntry(
				"LogOverrides",
				LOCTEXT("LogOverrides_Title", "Log Overrides"),
				LOCTEXT("LogOverrides_Tooltip", "Log Overrides"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([InEntity]()
					{
						UE::SceneGraphEditorUtil::LogOverrides(InEntity, UE::SceneGraphEditorUtil::EOverrideDescsOptions::IncludeOwnedSubObjects);
					})
				),
				EUserInterfaceActionType::Button,
				TEXT("EntityContextMenu_LogOverrides"));
			}));
	}

	// An entity that already has the component must always offer removal, even when enabling is unavailable.
	const bool bHasStreamingComponent = InEntity->HasComponentOfType<verse::streaming_component>();

	if ((bHasStreamingComponent || UE::EntityStreaming::IsEntityStreamingEnabled()) && InEntity->IsRootEntity())
	{
		InSection.AddDynamicEntry(
			"AddEntityStreamingSupport",
			FNewToolMenuSectionDelegate::CreateLambda(
				[InEntity](FToolMenuSection& InSection)
				{
					InSection.AddMenuEntry(
					"SetEntityStreamingSupport",
					InEntity->HasComponentOfType<verse::streaming_component>() ? 
						LOCTEXT("DisableEntityStreaming_Title", "Disable Entity Streaming Support") : 
						LOCTEXT("EnableEntityStreaming_Title", "Enable Entity Streaming Support"),
					InEntity->HasComponentOfType<verse::streaming_component>() ? 
						LOCTEXT("DisableEntityStreaming_Tooltip", "Disable Entity Streaming Support") : 
						LOCTEXT("EnableEntityStreaming_Tooltip", "Enable Entity Streaming Support"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([InEntity]()
						{
							if (!InEntity->RemoveComponentOfType<verse::streaming_component>())
							{
								UE::SceneGraphAPI::CreateComponent(InEntity, verse::streaming_component::StaticClass());
							}
						}),
						FCanExecuteAction::CreateLambda([InEntity]()
						{
							return true;
						}),
						FIsActionChecked::CreateLambda([InEntity]()
						{
							return InEntity->HasComponentOfType<verse::streaming_component>();
						})
					),
					EUserInterfaceActionType::Button,
					TEXT("EntityContextMenu_AddEntityStreamingSupport"));
				}));
	}
}

void FEntityContextMenu::FillComponentContextMenu(FToolMenuSection& InSection, TNotNull<verse::component*> InComponent)
{
	const UClass* VerseClass = InComponent->GetClass();
	if (ISolarisEditorModule::Get().CanOpenVerseClassInCurrentProject(VerseClass))
	{
		InSection.AddDynamicEntry(
		"OpenVerseClass",
		FNewToolMenuSectionDelegate::CreateLambda(
			[VerseClass](FToolMenuSection& DynamicSection)
			{
				DynamicSection.AddMenuEntry(
				"OpenVerseClass",
				LOCTEXT("OpenVerseClass_Title", "Open Verse Class"),
				LOCTEXT("OpenVerseClass_Tooltip", "Open the source file where this Verse class is defined in VS Code."),
				FSlateIcon(FSolarisEditorStyle::Get().GetStyleSetName(), FSolarisEditorStyle::VerseIcon),
				FUIAction(
					FExecuteAction::CreateLambda([VerseClass]()
					{
						ISolarisEditorModule& SolarisEditorModule = ISolarisEditorModule::Get();
						if (SolarisEditorModule.CanOpenVerseClassInCurrentProject(VerseClass))
						{
							SolarisEditorModule.OpenVerseClassInCurrentProject(VerseClass);
						}
					})
				),
				EUserInterfaceActionType::Button,
				TEXT("ComponentContextMenu_OpenVerseClass"));
			}));
	}

	if (IsLogOverridesEnabled())
	{
		InSection.AddDynamicEntry(
		"LogOverrides",
		FNewToolMenuSectionDelegate::CreateLambda(
			[InComponent](FToolMenuSection& DynamicSection)
			{
				DynamicSection.AddMenuEntry(
				"LogOverrides",
				LOCTEXT("LogOverrides_Title", "Log Overrides"),
				LOCTEXT("LogOverrides_Tooltip", "Log Overrides"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([InComponent]()
					{
						UE::SceneGraphEditorUtil::LogOverrides(InComponent, UE::SceneGraphEditorUtil::EOverrideDescsOptions::IncludeOwnedSubObjects);
					})
				),
				EUserInterfaceActionType::Button,
				TEXT("ComponentContextMenu_LogOverrides"));
			}));
	}

}

static FText GetEntityPrefabModeText(TNotNull<UEntityPrefab*> Prefab, bool bModeActive)
{
	FText Name = FText::FromString(Prefab->GetName());
	if (!bModeActive)
	{
		return FText::FormatOrdered(LOCTEXT("EditPrefabInplace_Start", "Edit '{0}' in-place"), Name);
	}
	else
	{
		return FText::FormatOrdered(LOCTEXT("EditPrefabInplace_StepInto", "Step into '{0}'"), Name);
	}
}

void FEntityContextMenu::FillMenu(UToolMenu* InMenu)
{
	/** Whether only entities are selected */
	bool bOnlySelectedEntities;

	/** The entities that are currently selected */
	TArray<TNotNull<verse::entity*>> SelectedEntities;

	if(!GetSelectionData(InMenu, SelectedEntities, bOnlySelectedEntities))
	{
		return;
	}

	if(!bOnlySelectedEntities)
	{
		return;
	}

	// Adding a child is the only entity operation that applies to the level entity, and the only prefab operation is replacing it with a level prefab
	for (TNotNull<verse::entity*> Entity : SelectedEntities)
	{
		if (verse::level_entity* LevelEntity = Cast<verse::level_entity>(Entity))
		{
			if (SelectedEntities.Num() == 1)
			{
				AddAddEntitySubMenu(InMenu->AddSection("EntitySection", LOCTEXT("EntitySectionName", "Entity"), FToolMenuInsert(NAME_None, EToolMenuInsertType::First)), LevelEntity);

				if (UE::LevelEntityStatics::bAllowLevelEntityPrefabs)
				{
					FToolMenuSection& LevelEntityPrefabSection = InMenu->AddSection("PrefabSection", LOCTEXT("PrefabSectionName", "Prefab"));
					UE::SceneGraphEditorUIUtil::AddReplaceLevelEntityMenuEntries(LevelEntityPrefabSection, LevelEntity);
				}
			}
			return;
		}
	}

	FToolMenuSection& EntitySection = InMenu->AddSection("EntitySection", LOCTEXT("EntitySectionName", "Entity"), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));

	if(SelectedEntities.Num() == 1)
	{
		AddAddEntitySubMenu(EntitySection, SelectedEntities[0]);
	}

	EntitySection.AddMenuEntry(
	"SaveAsPrefab",
	LOCTEXT("SaveAsPrefab_Title", "Save As Prefab..."),
	LOCTEXT("SaveAsPrefab_Tooltip", "Create a reusable prefab asset that contains the selected entities."),
	FSlateIcon(),
	FUIAction(
		FExecuteAction::CreateLambda([SelectedEntities]()
		{
			UE::SceneGraphEditorUtil::CreatePrefabFromEntities_UIAction(SelectedEntities);
		}),
		FCanExecuteAction::CreateLambda([SelectedEntities]
			{
				return UE::SceneGraphUtil::CanCreatePrefabFromEntities(SelectedEntities);
			}),
		FIsActionChecked(),
		FIsActionButtonVisible()
	),
	EUserInterfaceActionType::Button,
	TEXT("EntityContextMenu_SaveAsPrefab"));

	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		EntitySection.AddMenuEntry(
		"SaveSelectedEntities",
		LOCTEXT("SaveSelectedEntities_Title", "Save Selected Entities"),
		LOCTEXT("SaveSelectedEntities_Tooltip", "Save the external packages of the selected entities."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Save"),
		FUIAction(
			FExecuteAction::CreateLambda([SelectedEntities]()
			{
				TSet<UPackage*> PackagesToSave;
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					if (UPackage* EntityPackage = Entity->GetExternalPackage())
					{
						PackagesToSave.Add(EntityPackage);
					}
				}

				if (PackagesToSave.Num())
				{
					FEditorFileUtils::FPromptForCheckoutAndSaveParams SaveParams;
					SaveParams.bCheckDirty = false;
					SaveParams.bPromptToSave = false;
					SaveParams.bIsExplicitSave = true;

					FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave.Array(), SaveParams);
				}
			}),
			FCanExecuteAction::CreateLambda([SelectedEntities]
			{
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					if (Entity->GetExternalPackage())
					{
						return true;
					}
				}
				return false;
			}),
			FIsActionChecked(),
			FIsActionButtonVisible()
		),
		EUserInterfaceActionType::Button,
		TEXT("EntityContextMenu_SaveSelectedEntities"));

		EntitySection.AddMenuEntry(
		"CopyEntityFilePath",
		LOCTEXT("CopyEntityFilePath_Title", "Copy Selected Entities File Path"),
		LOCTEXT("CopyEntityFilePath_Tooltip", "Copy the file path of the packages the selected entities are saved in to the clipboard."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
		FUIAction(
			FExecuteAction::CreateLambda([SelectedEntities]()
			{
				TStringBuilder<1024> Result;
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					const UPackage* Package = Entity->GetPackage();
					if (!Package)
					{
						continue;
					}

					if (Result.Len() != 0)
					{
						Result.Append(LINE_TERMINATOR);
					}

					if (SelectedEntities.Num() > 1)
					{
						Result.Append(Entity->GetName());
						Result.Append(TEXT(": "));
					}

					FString LocalFullPath = FPaths::ConvertRelativePathToFull(Package->GetLoadedPath().GetLocalFullPath());
					FPaths::MakePlatformFilename(LocalFullPath);
					Result.Append(LocalFullPath);
				}

				if (Result.Len())
				{
					FPlatformApplicationMisc::ClipboardCopy(*Result);
				}
			})
		),
		EUserInterfaceActionType::Button,
		TEXT("EntityContextMenu_CopyEntityFilePath"));

		EntitySection.AddMenuEntry(
		"CopyEntityObjectPath",
		LOCTEXT("CopyEntityObjectPath_Title", "Copy Selected Entities Object Path"),
		LOCTEXT("CopyEntityObjectPath_Tooltip", "Copy the object path of the selected entities to the clipboard."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
		FUIAction(
			FExecuteAction::CreateLambda([SelectedEntities]()
			{
				TStringBuilder<1024> Result;
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					if (Result.Len() != 0)
					{
						Result.Append(LINE_TERMINATOR);
					}
					Result.Append(Entity->GetPathName());
				}

				if (Result.Len())
				{
					FPlatformApplicationMisc::ClipboardCopy(*Result);
				}
			})
		),
		EUserInterfaceActionType::Button,
		TEXT("EntityContextMenu_CopyEntityObjectPath"));

		EntitySection.AddMenuEntry(
		"OpenEntityInReferenceViewer",
		LOCTEXT("OpenEntityInReferenceViewer_Title", "Open Entity in Reference Viewer..."),
		LOCTEXT("OpenEntityInReferenceViewer_Tooltip", "Launches the reference viewer showing the references of the selected entity's package."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "ContentBrowser.ReferenceViewer"),
		FUIAction(
			FExecuteAction::CreateLambda([SelectedEntities]()
			{
				if (UPackage* Package = SelectedEntities[0]->GetPackage())
				{
					FAssetIdentifier AssetIdentifier(Package->GetFName());
					FEditorDelegates::OnOpenReferenceViewer.Broadcast({ AssetIdentifier }, FReferenceViewerParams());
				}
			}),
			FCanExecuteAction::CreateLambda([SelectedEntities]
			{
				TSet<FName> PackageNames;
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					if (UPackage* Package = Entity->GetPackage())
					{
						PackageNames.Add(Package->GetFName());
						if (PackageNames.Num() > 1)
						{
							return false;
						}
					}
				}
				return PackageNames.Num() == 1;
			}),
			FIsActionChecked(),
			FIsActionButtonVisible()
		),
		EUserInterfaceActionType::Button,
		TEXT("EntityContextMenu_OpenEntityInReferenceViewer"));
	}

	FillEntityContextMenu(EntitySection, SelectedEntities[0]);
	
	EntitySection.AddMenuEntry(
	"GroupEntities",
	LOCTEXT("GroupEntities_Title", "Group Under New Entity"),
	LOCTEXT("GroupEntities_Tooltip", "Create a new entity and make it the parent of the selected entities."),
	FSlateIcon(),
	FUIAction(
		FExecuteAction::CreateLambda([SelectedEntities]()
		{
			if (verse::entity* GroupEntity = UE::SceneGraphUtil::GroupEntities(SelectedEntities))
			{
				UE::SceneGraphEditorUtil::AddEntityToLevelEditorSelection(GroupEntity);
			}
		}),
		FCanExecuteAction::CreateLambda([SelectedEntities]
			{
				return UE::SceneGraphUtil::CanGroupEntities(SelectedEntities);
			}),
		FIsActionChecked(),
		FIsActionButtonVisible()
	),
	EUserInterfaceActionType::Button,
	TEXT("EntityContextMenu_GroupEntities"));

	// If actor proxies are used, we don't need Attach/Detach options, as the proxy actor context menu will
	//  already have them with handling through the actor proxies (note: if we did want the entity-based actions
	//  active even when actor proxies were used, we would need to add a proxy sync below).
	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		UE::SceneGraphEditorUIUtil::AddAttachToEntitySubMenu(EntitySection, SelectedEntities, GLevelEditorModeTools().AsWeak());

		EntitySection.AddMenuEntry(
		"DetachEntities",
		LOCTEXT("DetachEntities_Title", "Detach"),
		LOCTEXT("DetachEntities_Tooltip", "Detach the selected entities from their parent and make them children of the level entity."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([SelectedEntities]()
			{
				FScopedTransaction Transaction(LOCTEXT("DetachEntities", "Detach Entities"));
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Entity);
					if (!ensure(LevelEntityActor))
					{
						continue;
					}
					verse::entity* LevelEntity = LevelEntityActor->GetLevelEntity();
				
					if (Entity->GetParentNative() != LevelEntity)
					{
						// AddEntity appropriately handles detaching from the current parent
						UE::SceneGraphAPI::AddEntity(LevelEntity, Entity);
					}
				}
			}),
			FCanExecuteAction::CreateLambda([SelectedEntities]
			{
				// We allow detachment if no entity is undetachable (ie fails CanDeparent) and at least 
				//  one entity is attached to something other than the level entity (this matches actors and
				//  makes it easier to detach multiple things).
				bool bAtLeastOneDetachable = false;
				for (TNotNull<verse::entity*> Entity : SelectedEntities)
				{
					if (!UE::SceneGraphUtil::CanDeparent(Entity))
					{
						return false;
					}

					ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Entity);
					if (!ensure(LevelEntityActor))
					{
						return false;
					}
					if (Entity->GetParentNative() != LevelEntityActor->GetLevelEntity())
					{
						bAtLeastOneDetachable = true;
					}
				}
				return bAtLeastOneDetachable;
			}),
			FIsActionChecked(),
			FIsActionButtonVisible()
		),
		EUserInterfaceActionType::Button,
		TEXT("EntityContextMenu_DetachEntities"));
	}

	FToolMenuSection& PrefabSection = InMenu->AddSection("PrefabSection", LOCTEXT("PrefabSectionName", "Prefab"), FToolMenuInsert("EntitySection", EToolMenuInsertType::After));

	if (UEntityPrefabEditorMode::IsEnabled() && SelectedEntities.Num() == 1)
	{
		const static FName LevelEditorModuleName("LevelEditor");		
		const FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<const FLevelEditorModule>(LevelEditorModuleName);
		if (TSharedPtr<ILevelEditor> FirstLevelEditor = LevelEditorModule.GetFirstLevelEditor())
		{
			FEditorModeTools& ModeManager = FirstLevelEditor->GetEditorModeManager();
			TNotNull<verse::entity*> Entity = SelectedEntities.Last();
			
			UEntityPrefabEditorMode* Mode = Cast<UEntityPrefabEditorMode>(ModeManager.GetActiveScriptableMode(UEntityPrefabEditorMode::EM_EntityPrefabEditorModeId));
			if (TOptional<UEntityPrefabEditorMode::FSearchResult> Result = Mode ? Mode->FindEditablePrefab(Entity) : UEntityPrefabEditorMode::FindPotentiallyEditablePrefab(Entity))
			{
				/*
				 *  Edit "Asset" in-place / Step into "Asset"
				 */
				PrefabSection.AddMenuEntry(
					"EditPrefabInplace_Start",
					TAttribute<FText>::CreateLambda([Mode, Prefab = Result->Prefab]()
						{
							FText Name = FText::FromString(Prefab->GetName());
							if (Mode == nullptr)
							{
								return FText::FormatOrdered(LOCTEXT("EditPrefabInplace_Start", "Edit '{0}' in-place"), Name);
							}
							else
							{
								return FText::FormatOrdered(LOCTEXT("EditPrefabInplace_StepInto", "Step into '{0}'"), Name);
							}
						}),
					LOCTEXT("EditPrefabInplace_Start_Tooltip", "Edit the Prefab Asset in the level with the in-place editor mode."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([&ModeManager, Instance = Result->Instance]()
							{
								UEntityPrefabEditorMode::TryStartEditMode(ModeManager, Instance);
							}),
						FCanExecuteAction(),
						FIsActionChecked(),
						FIsActionButtonVisible()
					),
					EUserInterfaceActionType::Button,
					TEXT("EntityContextMenu_EditPrefabInplace_Start"));
			}
			else if (Mode && Mode->GetEntries().Num() > 1)
			{
				/*
				 *  Step out of "Asset"
				 */
				const verse::entity* Current = Mode->GetCurrentArchetype();
				if (Current == Entity || FForEachEntityHelper::IsAncestor(Entity, Current))
				{
					PrefabSection.AddMenuEntry(
						"EditPrefabInplace_StepOut",
						TAttribute<FText>::CreateLambda([Prefab = Mode->GetCurrentPrefab()]()
							{
								FText Name = FText::FromString(Prefab->GetName());
								return FText::FormatOrdered(LOCTEXT("EditPrefabInplace_StepOut", "Step out of '{0}'"), Name);
							}),
						LOCTEXT("EditPrefabInplace_StepOut_Tooltip", "Step out of the current Prefab Asset in the in-place editor mode."),
						FSlateIcon(),
						FUIAction(
							FExecuteAction::CreateLambda([Mode]()
								{
									Mode->StepOut();
								}),
							FCanExecuteAction(),
							FIsActionChecked(),
							FIsActionButtonVisible()
						),
						EUserInterfaceActionType::Button,
						TEXT("EntityContextMenu_EditPrefabInplace_StepOut"));
				}
			}

			if (Mode)
			{
				/*
				 *  Exit in-place mode completely
				 */
				PrefabSection.AddMenuEntry(
					"EditPrefabInplace_Exit",
					LOCTEXT("EditPrefabInplace_Exit", "Exit in-place editing"),
					LOCTEXT("EditPrefabInplace_Exit_Tooltip", "Exit the Entity Prefab in-place editor mode."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([Mode]()
						{
							Mode->Deactivate(UEntityPrefabEditorMode::EHandleChanges::PromptUser);
						}),
						FCanExecuteAction(),
						FIsActionChecked(),
						FIsActionButtonVisible()
					),
					EUserInterfaceActionType::Button,
					TEXT("EntityContextMenu_EditPrefabInplace_Exit"));
			}
		}
	}

	UE::SceneGraphEditorUIUtil::AddNYIMenuEntry(
	PrefabSection,
	"PushPrefabOverrides",
	LOCTEXT("PushPrefabOverrides_Title", "Promote All Overrides"),
	LOCTEXT("PushPrefabOverrides_Tooltip", "Apply all changes that have been made to this prefab instance back to its prefab asset."),
	FSlateIcon(),
	FUIAction(
		FExecuteAction::CreateLambda([SelectedEntities]()
		{
			for(TNotNull<verse::entity*> SelectedEntity: SelectedEntities)
			{
				UE::SceneGraphEditorUtil::PushPrefabOverrides(SelectedEntity);
			}
		}),
		FCanExecuteAction(),
		FIsActionChecked(),
		FIsActionButtonVisible::CreateLambda([SelectedEntities]
		{
			for(TNotNull<verse::entity*> SelectedEntity: SelectedEntities)
			{
				if (UE::SceneGraphEditorUtil::HasPrefabOverride(SelectedEntity))
				{
					return true;
				}
			}
			return false;
		})
	),
	EUserInterfaceActionType::Button,
	TEXT("EntityContextMenu_PushPrefabOverrides"));

	UE::SceneGraphEditorUIUtil::AddEntityOverrideOperationsMenuOptions(PrefabSection, SelectedEntities);

	UE::SceneGraphEditorUIUtil::AddReplaceEntitySubMenu(PrefabSection, SelectedEntities);
}

void FEntityContextMenu::FillEmptySelectionMenu(UToolMenu* InMenu)
{
	using namespace UE::Editor::DataStorage;

	const UTedsOutlinerMenuContext* TedsContext = InMenu->FindContext<UTedsOutlinerMenuContext>();
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!TedsContext || !TedsContext->OwningSceneOutliner || !Storage)
	{
		return;
	}

	// Folder and unloaded actor rows also land on this menu; only empty space and the world row add at the root
	SSceneOutliner& Outliner = *TedsContext->OwningSceneOutliner;
	for (const FSceneOutlinerTreeItemPtr& Item : Outliner.GetTree().GetSelectedItems())
	{
		const UE::Editor::Outliner::FTedsOutlinerTreeItem* TedsItem = Item ? Item->CastTo<UE::Editor::Outliner::FTedsOutlinerTreeItem>() : nullptr;
		if (!TedsItem || !Storage->HasColumns<FWorldTag>(TedsItem->GetRowHandle()))
		{
			return;
		}
	}

	// The outliner's own row says which world it shows, which is the PIE world while playing
	const RowHandle OutlinerRow = Storage->LookupMappedRow(UE::Editor::Outliner::MappingDomain, FMapKey(Outliner.GetOutlinerIdentifier()));
	const FTypedElementWorldColumn* WorldColumn = Storage->IsRowAvailable(OutlinerRow) ? Storage->GetColumn<FTypedElementWorldColumn>(OutlinerRow) : nullptr;
	const UWorld* World = WorldColumn ? WorldColumn->World.Get() : nullptr;
	ALevelEntity* LevelEntityActor = World && World->PersistentLevel ? ALevelEntity::GetLevelEntityActor(World->PersistentLevel) : nullptr;
	if (!LevelEntityActor)
	{
		return;
	}

	AddAddEntitySubMenu(InMenu->AddSection("EntitySection", LOCTEXT("EntitySectionName", "Entity"), FToolMenuInsert(NAME_None, EToolMenuInsertType::First)), LevelEntityActor->GetLevelEntity());
}

void FEntityContextMenu::AddAddEntitySubMenu(FToolMenuSection& InSection, TNotNull<verse::entity*> ParentEntity)
{
	// Snapshot the ambient scope now since the submenu is built on hover, after the push has unwound
	const UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();

	InSection.AddSubMenu(
	"AddEntityMenu",
	LOCTEXT("AddEntityMenu_Title", "Add Entity"),
	LOCTEXT("AddEntityMenu_Tooltip", "Create a new child entity or prefab instance."),
	FNewToolMenuDelegate::CreateRaw(this, &FEntityContextMenu::CreateAddEntitySubmenu, static_cast<verse::entity*>(ParentEntity), EditingScopeRow),
	false, // bInOpenSubMenuOnClick
	TAttribute<FSlateIcon>(),
	true, // bShouldCloseWindowAfterMenuSelection
	TEXT("EntityContextMenu_AddEntity"));
}

void FEntityContextMenu::CreateAddEntitySubmenu(UToolMenu* InMenu, verse::entity* SelectedEntity, UE::Editor::DataStorage::RowHandle EditingScopeRow)
{
	UE::SceneGraphEditorUIUtil::FillAddEntityMenu(InMenu, SelectedEntity,
		EntityContextMenuLocals::CreatePostAddEntityCallback(InMenu, SelectedEntity), EditingScopeRow);
}

bool FEntityContextMenu::GetSelectionData(UToolMenu* InMenu, TArray<TNotNull<verse::entity*>>& OutSelectedEntities, bool& bOutOnlySelectedEntities)
{
	if(UE::Editor::DataStorage::AreEditorDataStorageFeaturesEnabled())
	{
		UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS([&OutSelectedEntities](TNotNull<verse::entity*> SelectedEntity)
		{
			OutSelectedEntities.Add(SelectedEntity);
		});

		// We only have entities in the selection if there are any selected entities and no selected non entities
		bOutOnlySelectedEntities = OutSelectedEntities.Num() > 0 && !UE::SceneGraphEditorUtil::IsSomeNonEntitySelectedInTEDS();

		return true;
	}

	// Only support TEDS with disabled proxy selection

	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		return true;
	}
	
	// Fallback to use actor proxy to get selected entities
	ULevelEditorContextMenuContext* LevelEditorContext = InMenu->FindContext<ULevelEditorContextMenuContext>();
	if (!LevelEditorContext || !LevelEditorContext->LevelEditor.IsValid())
	{
		return false;
	}

	const UTypedElementSelectionSet* Selection = LevelEditorContext->CurrentSelection.Get();
	if (!Selection)
	{
		return false;
	}

	Selection->ForEachSelectedObject<AEntityProxyActor>([&OutSelectedEntities](const AEntityProxyActor* Proxy)
	{
		if (!ensureMsgf(IsValid(Proxy) && IsValid(Proxy->GetEntity()), TEXT("AEntityProxyActor proxy without an entity encountered in a selection.")))  
		{
			return true;
		}

		OutSelectedEntities.Add(Proxy->GetEntity());
		return true;
	});

	// Our selection set might have entities selected directly, rather than through AEntityProxyActor proxy actors.
	Selection->ForEachSelectedObject<verse::entity>([&OutSelectedEntities](verse::entity* Entity)
	{
		if (!ensureMsgf(Entity, TEXT("Null entity encountered in a selection.")))  
		{
			return true;
		}

		OutSelectedEntities.Add(Entity);
		return true;
	});

	bOutOnlySelectedEntities = OutSelectedEntities.Num() > 0 && Selection->GetNumSelectedElements() > 0;

	return true;
}

#undef LOCTEXT_NAMESPACE // EntityContextMenu
