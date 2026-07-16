// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabExportHooks.h"

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "Framework/Commands/UICommandList.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "LevelEditorActions.h"
#include "LevelEntity.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "SceneGraphEditorUtil.h"
#include "Selection.h"
#include "UnrealEdGlobals.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "EntityPrefabExportLog.h"
#include "EntityPrefabSaveDialog.h"
#include "EntityPrefabMeshGather.h"
#include "FBX/EntityPrefabFbxWriter.h"

namespace UE::Interchange::Exporter
{
	namespace Private
	{
		// Shared install state -- these hooks rebind both the ExportSelected and ExportAll commands
		// together, so a single set of handles manages the whole lifecycle.
		bool GAreHooksInstalled = false;
		FDelegateHandle GModulesChangedHandle;
		FDelegateHandle GLevelEditorCreatedHandle;

		bool CanExportSelected()
		{
			// Enable when scene-graph entities are selected (they live in the TEDS selection, not the actor
			// selection), or when the stock condition for a regular-actor export holds.
			if (UE::SceneGraphEditorUtil::IsSomeEntitySelectedInTEDS())
			{
				return true;
			}
			return GEditor != nullptr
				&& GEditor->GetSelectedActors() != nullptr
				&& GEditor->GetSelectedActors()->Num() > 0
				&& GUnrealEd != nullptr
				&& !GUnrealEd->IsWorldSettingsSelected();
		}

		// Common export tail: gather the given entities into a node container, prompt for a destination, and
		// route through the Interchange writer.
		void ExportEntities(TArrayView<verse::entity*> Entities)
		{
			TStrongObjectPtr<UInterchangeBaseNodeContainer> Container(
				NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage(), NAME_None, RF_Transient));
			const int32 NumMeshes = GatherFromEntities(Entities, *Container);

			if (NumMeshes == 0)
			{
				UE_LOGF(LogInterchangePrefabExport, Warning, "  -> no meshes gathered, aborting");
				return;
			}

			FString FilePath;
			if (!PromptForSavePath(FilePath,
				NSLOCTEXT("InterchangeSceneGraphEditor", "ExportEntityFbxDialogTitle", "Export Entity as FBX"),
				TEXT("FBX File (*.fbx)|*.fbx"), TEXT("fbx")))
			{
				return;
			}

			UE_LOGF(LogInterchangePrefabExport, Display, "  -> exporting %d meshes to %ls", NumMeshes, *FilePath);
			ExportToFbx(Container.Get(), FilePath, /*bAutomated=*/false);
		}

		void HandleExportSelected()
		{
			// Scene-graph entities live in the TEDS selection, not the actor selection (entity proxy actors
			// are gone when SceneGraph.EntityProxyActors.Enabled is off). If no entity is selected, defer to
			// the stock implementation so lights, cameras, BSP, and regular actors export unchanged.
			if (!UE::SceneGraphEditorUtil::IsSomeEntitySelectedInTEDS())
			{
				UE_LOGF(LogInterchangePrefabExport, Display, "  -> no entity selected, falling through to stock ExportSelected");
				FLevelEditorActionCallbacks::ExportSelected_Clicked();
				return;
			}

			TArray<verse::entity*> SelectedEntities;
			UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS(
				[&SelectedEntities](TNotNull<verse::entity*> Entity)
				{
					SelectedEntities.Add(Entity);
				});

			UE_LOGF(LogInterchangePrefabExport, Display, "  -> exporting %d selected entities", SelectedEntities.Num());
			ExportEntities(SelectedEntities);
		}

		void HandleExportAll()
		{
			// Collect every scene-graph entity in the editor world by walking each level's ALevelEntity root.
			TArray<verse::entity*> AllEntities;
			if (UWorld* World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr)
			{
				for (ULevel* Level : World->GetLevels())
				{
					if (Level == nullptr)
					{
						continue;
					}
					ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Level);
					if (LevelEntityActor == nullptr)
					{
						continue; // level has no scene-graph entities
					}
					FForEachEntityHelper::ForEachEntityAndDescendants(
						LevelEntityActor->GetLevelEntity(),
						[&AllEntities](TNotNull<verse::entity*> Entity)
						{
							AllEntities.Add(Entity);
							return true;
						},
						/*bIncludeStartingEntity=*/false);
				}
			}

			if (AllEntities.IsEmpty())
			{
				// No scene-graph entities in the level -- defer to the stock whole-level export so BSP,
				// lights, and every other actor type continue to flow through unchanged.
				UE_LOGF(LogInterchangePrefabExport, Verbose, "  -> no entities, falling through to stock ExportAll");
				FLevelEditorActionCallbacks::ExportAll_Clicked();
				return;
			}

			UE_LOGF(LogInterchangePrefabExport, Verbose, "  -> exporting %d entities (whole level)", AllEntities.Num());
			ExportEntities(AllEntities);
		}

		// Rebind both export commands on a single command list. ExportAll has no stock CanExecute
		// binding (it is always enabled), so neither do we.
		void RebindCommandList(const TSharedRef<FUICommandList>& CommandList, bool bUseEntityAware)
		{
			const FLevelEditorCommands& Commands = FLevelEditorCommands::Get();

			CommandList->UnmapAction(Commands.ExportSelected);
			CommandList->UnmapAction(Commands.ExportAll);

			if (bUseEntityAware)
			{
				CommandList->MapAction(
					Commands.ExportSelected,
					FExecuteAction::CreateStatic(&HandleExportSelected),
					FCanExecuteAction::CreateStatic(&CanExportSelected));
				CommandList->MapAction(
					Commands.ExportAll,
					FExecuteAction::CreateStatic(&HandleExportAll));
			}
			else
			{
				CommandList->MapAction(
					Commands.ExportSelected,
					FExecuteAction::CreateStatic(&FLevelEditorActionCallbacks::ExportSelected_Clicked),
					FCanExecuteAction::CreateStatic(&FLevelEditorActionCallbacks::ExportSelected_CanExecute));
				CommandList->MapAction(
					Commands.ExportAll,
					FExecuteAction::CreateStatic(&FLevelEditorActionCallbacks::ExportAll_Clicked));
			}
		}

		// Each SLevelEditor widget builds its own FUICommandList at construction by Append-ing a snapshot
		// of GlobalLevelEditorActions. Rebinding the global is therefore not enough: any widget already
		// constructed retains the stock binding in its private copy. We must also reach into every existing
		// widget's command list and into every widget created later via OnLevelEditorCreated.
		void ApplyToAllInstances(FLevelEditorModule& LevelEditor, bool bUseEntityAware)
		{
			// 1. Global list -- future widgets pick this up via SLevelEditor::BindCommands.
			RebindCommandList(LevelEditor.GetGlobalLevelEditorActions(), bUseEntityAware);

			// 2. Already-constructed level editor widget.
			if (TSharedPtr<ILevelEditor> Existing = LevelEditor.GetFirstLevelEditor())
			{
				if (const TSharedPtr<FUICommandList>& WidgetList = Existing->GetLevelEditorActions())
				{
					RebindCommandList(WidgetList.ToSharedRef(), bUseEntityAware);
				}
			}
		}

		void OnLevelEditorCreated(TSharedPtr<ILevelEditor> NewLevelEditor)
		{
			if (!NewLevelEditor.IsValid())
			{
				return;
			}
			if (const TSharedPtr<FUICommandList>& WidgetList = NewLevelEditor->GetLevelEditorActions())
			{
				RebindCommandList(WidgetList.ToSharedRef(), /*bUseEntityAware=*/true);
			}
		}

		void InstallHooks()
		{
			if (GAreHooksInstalled)
			{
				return;
			}
			if (!FModuleManager::Get().IsModuleLoaded(TEXT("LevelEditor")))
			{
				return;
			}

			FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
			ApplyToAllInstances(LevelEditor, /*bUseEntityAware=*/true);
			GLevelEditorCreatedHandle = LevelEditor.OnLevelEditorCreated().AddStatic(&OnLevelEditorCreated);

			GAreHooksInstalled = true;
		}

		void OnModulesChanged(FName ModuleName, EModuleChangeReason Reason)
		{
			if (Reason == EModuleChangeReason::ModuleLoaded && ModuleName == TEXT("LevelEditor"))
			{
				InstallHooks();
			}
		}
	} // namespace Private

	void RegisterExportHooks()
	{
		if (FModuleManager::Get().IsModuleLoaded(TEXT("LevelEditor")))
		{
			Private::InstallHooks();
		}
		else
		{
			Private::GModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddStatic(&Private::OnModulesChanged);
		}
	}

	void UnregisterExportHooks()
	{
		if (Private::GModulesChangedHandle.IsValid())
		{
			FModuleManager::Get().OnModulesChanged().Remove(Private::GModulesChangedHandle);
			Private::GModulesChangedHandle.Reset();
		}

		if (!Private::GAreHooksInstalled)
		{
			return;
		}

		if (FModuleManager::Get().IsModuleLoaded(TEXT("LevelEditor")))
		{
			FLevelEditorModule& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));

			if (Private::GLevelEditorCreatedHandle.IsValid())
			{
				LevelEditor.OnLevelEditorCreated().Remove(Private::GLevelEditorCreatedHandle);
				Private::GLevelEditorCreatedHandle.Reset();
			}

			Private::ApplyToAllInstances(LevelEditor, /*bUseEntityAware=*/false);
		}

		Private::GAreHooksInstalled = false;
	}

} // namespace UE::Interchange::Exporter
