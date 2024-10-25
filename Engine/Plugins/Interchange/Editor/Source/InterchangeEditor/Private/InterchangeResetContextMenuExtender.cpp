// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeResetContextMenuExtender.h"

#include "Algo/AnyOf.h"
#include "AssetToolsModule.h"
#include "ContentBrowserMenuContexts.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Engine.h"
#include "Engine/Selection.h"
#include "EngineUtils.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InterchangeAssetUserData.h"
#include "InterchangeImportReset.h"
#include "InterchangeLevelFactoryNode.h"
#include "InterchangeManager.h"
#include "InterchangeSceneImportAsset.h"
#include "LevelEditor.h"
#include "LevelEditorMenuContext.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceComponent.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "LevelInstance/LevelInstanceEditorPivotActor.h"
#include "LevelInstance/LevelInstanceSettings.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "ToolMenu.h"
#include "ToolMenuDelegates.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"

#define LOCTEXT_NAMESPACE "InterchangeResetContextMenuHandler"

namespace UE::Interchange::InterchangeReset
{
	bool CanResetWorld(const UWorld* World)
	{
		if (AWorldSettings* WorldSettings = World->GetWorldSettings())
		{
			return WorldSettings->HasAssetUserDataOfClass(TSubclassOf<UAssetUserData>(UInterchangeLevelAssetUserData::StaticClass()));
		}

		return false;
	}

	bool CanResetActor(const AActor* Actor)
	{
		if (const ALevelInstance* LevelInstanceActor = Cast<ALevelInstance>(Actor))
		{
			const TSoftObjectPtr<UWorld>& WorldObjectPtr = LevelInstanceActor->GetWorldAsset();
			if (const UWorld* ReferencedWorld = Cast<UWorld>(WorldObjectPtr.ToSoftObjectPath().TryLoad()))
			{
				return CanResetWorld(ReferencedWorld);
			}
		}
		else
		{
			TSubclassOf<UAssetUserData> InterchangeAssetUserDataClass(UInterchangeAssetUserData::StaticClass());
			for (UActorComponent* Component : Actor->GetComponents())
			{
				if (Component->HasAssetUserDataOfClass(InterchangeAssetUserDataClass))
				{
					return true;
				}
			}
		}

		return false;
	}

	UInterchangeSceneImportAsset* GetSceneImportAssetFromPath(const FSoftObjectPath& SoftObjectPath)
	{
		if (UInterchangeSceneImportAsset* SceneImportAsset = Cast<UInterchangeSceneImportAsset>(SoftObjectPath.TryLoad()))
		{
			return SceneImportAsset;
		}

		return nullptr;
	}


	UInterchangeSceneImportAsset* GetSceneImportAssetForWorld(const UWorld* ReferencedWorld)
	{
		if (AWorldSettings* WorldSettings = ReferencedWorld->GetWorldSettings())
		{
			if (UInterchangeLevelAssetUserData* AssetUserData = Cast<UInterchangeLevelAssetUserData>(WorldSettings->GetAssetUserDataOfClass(TSubclassOf<UAssetUserData>(UInterchangeLevelAssetUserData::StaticClass()))))
			{
				if (!AssetUserData->SceneImportPaths.IsEmpty())
				{
					return GetSceneImportAssetFromPath(AssetUserData->SceneImportPaths[0]);
				}
			}
		}

		return nullptr;
	}

	UInterchangeSceneImportAsset* GetSceneImportAsset(AActor* ImportedActor)
	{
		if (const ALevelInstance* LevelInstanceActor = Cast<ALevelInstance>(ImportedActor))
		{
			const TSoftObjectPtr<UWorld>& WorldObjectPtr = LevelInstanceActor->GetWorldAsset();
			if (const UWorld* ReferencedWorld = Cast<UWorld>(WorldObjectPtr.ToSoftObjectPath().TryLoad()))
			{
				if (UInterchangeSceneImportAsset* SceneImportAsset = GetSceneImportAssetForWorld(ReferencedWorld))
				{
					return SceneImportAsset;
				}
			}
		}
		else
		{
			const TSubclassOf<UAssetUserData> InterchangeAssetUserDataClass(UInterchangeAssetUserData::StaticClass());
			
			for (UActorComponent* Component : ImportedActor->GetComponents())
			{
				if (UInterchangeAssetUserData* AssetUserData = Cast<UInterchangeAssetUserData>(Component->GetAssetUserDataOfClass(InterchangeAssetUserDataClass)))
				{
					if (const FString* SceneImportAssetPathString = AssetUserData->MetaData.Find(Constants::SceneImportAssetPathKey))
					{
						if (UInterchangeSceneImportAsset* SceneImportAsset = GetSceneImportAssetFromPath(*SceneImportAssetPathString);
							SceneImportAsset && SceneImportAsset->ContainsObject(ImportedActor))
						{
							return SceneImportAsset;
						}
					}
				}
			}
		}

		return nullptr;
	}
	
	bool ExecuteLevelInstanceReset(const UInterchangeSceneImportAsset* SceneImportAsset, ALevelInstance* LevelInstanceActor)
	{
		if (!LevelInstanceActor || !SceneImportAsset)
		{
			return false;
		}

		ILevelInstanceInterface* LevelInstance = Cast<ILevelInstanceInterface>(LevelInstanceActor);

		const TSoftObjectPtr<UWorld>& WorldObjectPtr = LevelInstanceActor->GetWorldAsset();

		if (const UWorld* World = Cast<UWorld>(WorldObjectPtr.ToSoftObjectPath().TryLoad()))
		{
			const bool bWasPrevEditing = LevelInstance->IsEditing();
			if (!bWasPrevEditing && LevelInstance->CanEnterEdit())
			{
				LevelInstance->EnterEdit(LevelInstanceActor);
			}

			FInterchangeResetParameters ResetParameters(SceneImportAsset);

			// Filter nodes
			if (CCvarInterchangeResetFilteredNodes->GetBool())
			{
				if (ULevel* LoadedLevel = LevelInstance->GetLoadedLevel())
				{
					TArray<AActor*> SceneActors = LoadedLevel->Actors;
					SceneActors.Add(LevelInstanceActor);

					TSet<const UInterchangeFactoryBaseNode*> TempFilteredFactoryNodes;
					for (AActor* Child : SceneActors)
					{
						if (const UInterchangeFactoryBaseNode* FactoryNode = SceneImportAsset->GetFactoryNode(Child))
						{
							TempFilteredFactoryNodes.Add(FactoryNode);
						}
					}
					ResetParameters.FilteredNodes = MoveTemp(TempFilteredFactoryNodes);
				}
			}

			FInterchangeReset::ExecuteReset(ResetParameters);
#if WITH_EDITOR
			// Make sure transformation is up to date after registration as its possible LevelInstance actor can get unregistered when editing properties
			// through Details panel. In this case the ULevelInstanceComponent might not be able to update the ALevelInstanceEditorInstanceActor transform.
			LevelInstance->GetLevelInstanceComponent()->UpdateEditorInstanceActor();
#endif
			GEditor->RedrawAllViewports();

			if (!bWasPrevEditing && LevelInstance->CanExitEdit())
			{
				LevelInstance->ExitEdit();
			}

			return true;
		}
		
		return false;
	}

	bool ExecuteLevelInstanceReset(TPair<UInterchangeSceneImportAsset*, ALevelInstance*> ResetDataPair)
	{
		return ExecuteLevelInstanceReset(ResetDataPair.Key, ResetDataPair.Value);
	}

	void ResetActors(TArray<AActor*> SelectedActors)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Interchange_Actors_ContextMenuReset)
		TMap<UInterchangeSceneImportAsset*, FInterchangeResetParameters> BatchedReset;
		TMap<UInterchangeSceneImportAsset*, ALevelInstance*> LevelInstanceResets;

		for (AActor* Actor : SelectedActors)
		{
			if (!Actor)
			{
				continue;
			}

			if (UInterchangeSceneImportAsset* SceneImportAsset = GetSceneImportAsset(Actor))
			{
				if (ALevelInstance* LevelInstanceActor = Cast<ALevelInstance>(Actor))
				{
					if (!LevelInstanceResets.Contains(SceneImportAsset))
					{
						// It is enough to reset just one of the level instances as the changes would also be applied to all other when the reset is committed.
						LevelInstanceResets.Emplace(SceneImportAsset, LevelInstanceActor);
					}
				}
				else
				{
					if (!BatchedReset.Contains(SceneImportAsset))
					{
						BatchedReset.Emplace(SceneImportAsset, SceneImportAsset);
					}

					if (CCvarInterchangeResetFilteredNodes->GetBool())
					{
						if (const UInterchangeFactoryBaseNode* FactoryNode = SceneImportAsset->GetFactoryNode(Actor))
						{
							BatchedReset[SceneImportAsset].FilteredNodes.Add(FactoryNode);
						}
					}
				}
			}
		}

		for (TPair<UInterchangeSceneImportAsset*, FInterchangeResetParameters>& ResetDataPair : BatchedReset)
		{
			// As these are all actors in the scene, no need to do anything else to reset them.
			FInterchangeReset::ExecuteReset(ResetDataPair.Value);
		}

		for (TPair<UInterchangeSceneImportAsset*, ALevelInstance*>& ResetDataPair : LevelInstanceResets)
		{
			ExecuteLevelInstanceReset(ResetDataPair);
		}

		GEditor->RedrawAllViewports();
	}

	TSharedRef<FExtender> OnExtendLevelEditorActorSelectionMenu(const TSharedRef<FUICommandList> CommandList, TArray<AActor*> SelectedActors)
	{
		TSharedRef<FExtender> Extender = MakeShared<FExtender>();

		bool bShouldExtendActorActions = false;

		for (AActor* Actor : SelectedActors)
		{
			if (CanResetActor(Actor))
			{
				bShouldExtendActorActions = true;
				break;
			}
		}

		if (bShouldExtendActorActions)
		{
			// Add the Interchange actions sub-menu extender
			Extender->AddMenuExtension("ActorTypeTools", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateLambda(
				[SelectedActors](FMenuBuilder& MenuBuilder)
				{
					MenuBuilder.BeginSection("Interchange", LOCTEXT("InterchangeMenuSection", "Interchange"));
					MenuBuilder.AddMenuEntry(
						NSLOCTEXT("InterchangeActions", "ObjectContext_ResetInterchange", "Reset Properties"),
						NSLOCTEXT("InterchangeActions", "ObjectContext_ResetInterchangeTooltip", "Resets overridden values with the values from Interchange Import"),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), "SourceControl.Actions.Refresh"),
						FUIAction(FExecuteAction::CreateStatic(&ResetActors, SelectedActors), FCanExecuteAction()));
					MenuBuilder.EndSection();
				}));
		}

		return Extender;
	}

	namespace LevelContextMenuHelpers
	{
		void UpdateLevelInstanceActorWorld(ALevelInstance* LevelInstanceActor, UWorld* ReferencedWorld)
		{
#if WITH_EDITORONLY_DATA
			UWorld* ParentWorld = LevelInstanceActor->GetWorld();

			// Make sure newly created level asset gets scanned
			ULevel::ScanLevelAssets(ReferencedWorld->GetPackage()->GetName());

			ParentWorld->PreEditChange(nullptr);

			LevelInstanceActor->SetWorldAsset(ReferencedWorld);
			LevelInstanceActor->UpdateLevelInstanceFromWorldAsset();
			LevelInstanceActor->LoadLevelInstance();

			//Reference world must be cleanup since they are not the main world.
			//This remove all the world managers and prevent GC issue when unloading the main world referencing this world.
			if (ReferencedWorld->bIsWorldInitialized)
			{
				ReferencedWorld->CleanupWorld();
			}

			ParentWorld->PostEditChange();
#endif
		}

		bool CanExecuteResetLevel(const FToolMenuContext& InContext)
		{
			const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
			TArray<UWorld*> Worlds = Context->LoadSelectedObjects<UWorld>();
			return Algo::AnyOf(Worlds, [](UWorld* World)
				{
					return World && CanResetWorld(World);
				});
		}

		void ExecuteResetOneLevel(UWorld* World, const UInterchangeSceneImportAsset* SceneImportAsset)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Interchange_Level_ContextMenuReset)
			if (!World || !SceneImportAsset)
			{
				return;
			}

			FWorldContext& EditorWorldContext = GEditor->GetEditorWorldContext();
			if (UWorld* EditorWorld = EditorWorldContext.World())
			{
				FActorSpawnParameters SpawnParameters;
				SpawnParameters.Name = FName(World->GetMapName());
				SpawnParameters.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
				SpawnParameters.OverrideLevel = EditorWorld->PersistentLevel;
				SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

				if (ALevelInstance* SpawnedActor = EditorWorld->SpawnActor<ALevelInstance>(ALevelInstance::StaticClass(), SpawnParameters))
				{
					if (!SpawnedActor->GetRootComponent())
					{
						USceneComponent* RootComponent = NewObject<USceneComponent>(SpawnedActor, USceneComponent::GetDefaultSceneRootVariableName(), RF_Transactional);
#if WITH_EDITORONLY_DATA
						RootComponent->bVisualizeComponent = true;
#endif
						SpawnedActor->SetRootComponent(RootComponent);
						SpawnedActor->AddInstanceComponent(RootComponent);
					}

					UpdateLevelInstanceActorWorld(SpawnedActor, World);
					if (ExecuteLevelInstanceReset(SceneImportAsset, SpawnedActor))
					{
						GEditor->SelectNone(true, true);
					}

					SpawnedActor->Destroy();
				}
			}
		}

		void ExecuteResetLevel(const FToolMenuContext& InContext)
		{
			const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
			TArray<UWorld*> Worlds = Context->LoadSelectedObjects<UWorld>();

			for (UWorld* World : Worlds)
			{
				if (UInterchangeSceneImportAsset* SceneImportAsset = GetSceneImportAssetForWorld(World))
				{
					ExecuteResetOneLevel(World, SceneImportAsset);
				}
			}
		}
	}
} //ns UE::Interchange::InterchangeReset

static FDelayedAutoRegisterHelper DelayedAutoRegisterLevelContextMenu(EDelayedRegisterRunPhase::EndOfEngineInit, [] {
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
			UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UWorld::StaticClass());

			if (!Menu->FindSection("Interchange"))
			{
				const FToolMenuInsert MenuInsert(NAME_None, EToolMenuInsertType::First);
				Menu->AddSection("Interchange", LOCTEXT("Level_ResetSection", "Interchange"), MenuInsert);
			}
			FToolMenuSection& Section = Menu->FindOrAddSection("Interchange");

			Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
				{
					const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InSection.Context);

					if (Context->SelectedAssets.Num() != 1)
					{
						return;
					}

					bool bAddResetSection = false;

					const FAssetData& WorldAsset = Context->SelectedAssets[0];
					if (Context->SelectedAssets[0].IsInstanceOf<UWorld>() && Context->SelectedAssets[0].IsAssetLoaded())
					{
						if (UWorld* World = Cast<UWorld>(Context->SelectedAssets[0].GetAsset()))
						{
							if (AWorldSettings* WorldSettings = World->GetWorldSettings())
							{
								if (WorldSettings->HasAssetUserDataOfClass(TSubclassOf<UAssetUserData>(UInterchangeLevelAssetUserData::StaticClass())))
								{
									bAddResetSection = true;
								}
							}
						}
					}

					if (bAddResetSection)
					{
						using namespace UE::Interchange::InterchangeReset;

						const TAttribute<FText> Label = LOCTEXT("Level_ResetScene", "Reset Properties");
						const TAttribute<FText> ToolTip = LOCTEXT("Level_ResetSceneTooltip", "Reset the level to original pipeline properties.");
						const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "SourceControl.Actions.Refresh");

						FToolUIAction UIAction;
						UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&LevelContextMenuHelpers::ExecuteResetLevel);
						UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&LevelContextMenuHelpers::CanExecuteResetLevel);

						InSection.AddMenuEntry("Level_ResetScene", Label, ToolTip, Icon, UIAction);
					}
				}));
		}));
	});

FDelegateHandle FInterchangeResetContextMenuExtender::LevelEditorExtenderDelegateHandle;

void FInterchangeResetContextMenuExtender::SetupLevelEditorContextMenuExtender()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked< FLevelEditorModule >("LevelEditor");
	TArray< FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors >& CBMenuExtenderDelegates = LevelEditorModule.GetAllLevelViewportContextMenuExtenders();

	CBMenuExtenderDelegates.Add(FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors::CreateStatic(&UE::Interchange::InterchangeReset::OnExtendLevelEditorActorSelectionMenu));
	LevelEditorExtenderDelegateHandle = CBMenuExtenderDelegates.Last().GetHandle();
}

void FInterchangeResetContextMenuExtender::RemoveLevelEditorContextMenuExtender()
{
	if (LevelEditorExtenderDelegateHandle.IsValid() && FModuleManager::Get().IsModuleLoaded("LevelEditor"))
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked< FLevelEditorModule >("LevelEditor");
		TArray< FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors >& CBMenuExtenderDelegates = LevelEditorModule.GetAllLevelViewportContextMenuExtenders();
		CBMenuExtenderDelegates.RemoveAll(
			[&](const FLevelEditorModule::FLevelViewportMenuExtender_SelectedActors& Delegate)
			{
				return Delegate.GetHandle() == LevelEditorExtenderDelegateHandle;
			}
		);
	}
}

#undef LOCTEXT_NAMESPACE // "InterchangeResetContextMenuHandler"