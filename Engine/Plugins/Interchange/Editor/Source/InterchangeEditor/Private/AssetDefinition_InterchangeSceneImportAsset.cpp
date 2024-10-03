// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_InterchangeSceneImportAsset.h"

#include "InterchangeAssetImportData.h"
#include "InterchangeAssetUserData.h"
#include "InterchangeEditorModule.h"
#include "InterchangeImportReset.h"
#include "InterchangeLevelFactoryNode.h"
#include "InterchangeManager.h"
#include "InterchangeSceneImportAsset.h"

#include "ContentBrowserMenuContexts.h"
#include "EditorReimportHandler.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "GameFramework/WorldSettings.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceComponent.h"
#include "Misc/App.h"
#include "Misc/DelayedAutoRegister.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"

#if WITH_EDITOR
#include "Editor/EditorEngine.h"
extern UNREALED_API UEditorEngine* GEditor;
#endif

#define LOCTEXT_NAMESPACE "AssetDefinition_InterchangeSceneImportAsset"

FAssetCategoryPath UAssetDefinition_InterchangeSceneImportAsset::Interchange(LOCTEXT("Interchange_Category_Path", "Interchange"));

EAssetCommandResult UAssetDefinition_InterchangeSceneImportAsset::OpenAssets(const FAssetOpenArgs& /*OpenArgs*/) const
{
	return EAssetCommandResult::Handled;
}

UThumbnailInfo* UAssetDefinition_InterchangeSceneImportAsset::LoadThumbnailInfo(const FAssetData& InAssetData) const
{
	return UE::Editor::FindOrCreateThumbnailInfo(InAssetData.GetAsset(), USceneThumbnailInfo::StaticClass());
}

namespace MenuExtension_InterchangeSceneImportAsset
{
	ALevelInstance* SpawnLevelInstanceInEditor(FName AssetName)
	{
		FWorldContext& EditorWorldContext = GEditor->GetEditorWorldContext();
		if (UWorld* EditorWorld = EditorWorldContext.World())
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.Name = AssetName;
			SpawnParameters.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
			SpawnParameters.OverrideLevel = EditorWorld->PersistentLevel;
			SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

			return EditorWorld->SpawnActor<ALevelInstance>(ALevelInstance::StaticClass(), SpawnParameters);
		}

		return nullptr;
	}

	void InitializeLevelInstance(ALevelInstance* LevelInstanceActor, UWorld* ReferencedWorld)
	{
		if (!LevelInstanceActor->GetRootComponent())
		{
			USceneComponent* RootComponent = NewObject<USceneComponent>(LevelInstanceActor, USceneComponent::GetDefaultSceneRootVariableName(), RF_Transactional);
#if WITH_EDITORONLY_DATA
			RootComponent->bVisualizeComponent = true;
#endif
			LevelInstanceActor->SetRootComponent(RootComponent);
			LevelInstanceActor->AddInstanceComponent(RootComponent);
		}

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

	ULevel* GetOriginalLevel(UInterchangeSceneImportAsset* Asset)
	{
		TArray<FSoftObjectPath> SceneSoftObjectPaths;
		Asset->GetSceneSoftObjectPaths(SceneSoftObjectPaths);
		for (const FSoftObjectPath& SoftObjectPath : SceneSoftObjectPaths)
		{
			if (AActor* Actor = Cast<AActor>(SoftObjectPath.TryLoad()))
			{
				if (!Actor->IsA<ALevelInstance>())
				{
					return Actor->GetLevel();
				}
			}
		}
		return nullptr;
	}

	void ExecuteResetOneAsset(UInterchangeSceneImportAsset* Asset, const FString& FilePath)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Interchange_SceneImportAsset_ContextMenuReset)
		FInterchangeResetParameters ResetParameters(Asset);

		const FSoftObjectPath CurrentSceneImportObjectPath(Asset);
		const TSubclassOf<UAssetUserData> AssetUserDataClass(UInterchangeLevelAssetUserData::StaticClass());

		ResetParameters.PreResetDelegates.OnNodeProcessed.BindLambda([SceneImportAsset = Asset, &CurrentSceneImportObjectPath, &AssetUserDataClass](FInterchangeResetParameters& ResetParameters, const UInterchangeFactoryBase* Factory, const UInterchangeFactoryBaseNode* FactoryNode)
		{
			if (const UInterchangeLevelFactoryNode* LevelFactoryNode = Cast<UInterchangeLevelFactoryNode>(FactoryNode))
			{
				bool bShouldCreateLevel = false;
				LevelFactoryNode->GetCustomShouldCreateLevel(bShouldCreateLevel);
								
				if(bShouldCreateLevel)
				{
					FSoftObjectPath WorldPath;
					if (LevelFactoryNode->GetCustomReferenceObject(WorldPath))
					{
						if (UWorld* ReferencedWorld = Cast<UWorld>(WorldPath.TryLoad()))
						{
							if (AWorldSettings* WorldSettings = ReferencedWorld->GetWorldSettings())
							{
								if (UInterchangeLevelAssetUserData* AssetUserData = Cast<UInterchangeLevelAssetUserData>(WorldSettings->GetAssetUserDataOfClass(AssetUserDataClass)))
								{
									bool bShouldCreateLevelInstance = false;
									for (const FSoftObjectPath& SceneImportAssetPath : AssetUserData->SceneImportPaths)
									{
										if (SceneImportAssetPath == CurrentSceneImportObjectPath)
										{
											bShouldCreateLevelInstance = true;
											break;
										}
									}

									if (!bShouldCreateLevelInstance)
									{
										return;
									}

									TObjectPtr<ALevelInstance> LevelInstance = SpawnLevelInstanceInEditor(FName(ReferencedWorld->GetName()));
									if (IsValid(LevelInstance))
									{
										InitializeLevelInstance(LevelInstance, ReferencedWorld);
										if (!ResetParameters.ResetContextData->ObjectsSpawnedDuringReset.Contains(FactoryNode))
										{
											ResetParameters.ResetContextData->ObjectsSpawnedDuringReset.Emplace(FactoryNode, TArray<TObjectPtr<UObject>>());
										}
										
										ResetParameters.ResetContextData->ObjectsSpawnedDuringReset[FactoryNode].Add(LevelInstance);

										if (LevelInstance->CanEnterEdit())
										{
											LevelInstance->EnterEdit();
										}
									}
								}
							}
						}
					}
				}
			}
		});

		ResetParameters.PostResetDelegates.OnNodeProcessed.BindLambda([SceneImportAsset = Asset, &CurrentSceneImportObjectPath, &AssetUserDataClass](FInterchangeResetParameters& ResetParameters, const UInterchangeFactoryBase* Factory, const UInterchangeFactoryBaseNode* FactoryNode)
			{
				if (const UInterchangeLevelFactoryNode* LevelFactoryNode = Cast<UInterchangeLevelFactoryNode>(FactoryNode))
				{
					bool bShouldCreateLevel = false;
					LevelFactoryNode->GetCustomShouldCreateLevel(bShouldCreateLevel);

					if (bShouldCreateLevel)
					{
						if (ResetParameters.ResetContextData->ObjectsSpawnedDuringReset.Contains(FactoryNode))
						{
							for (TObjectPtr<UObject>& SpawnedObject : ResetParameters.ResetContextData->ObjectsSpawnedDuringReset[FactoryNode])
							{
								if (ALevelInstance* LevelInstance = Cast<ALevelInstance>(SpawnedObject))
								{
									if (LevelInstance->IsEditing())
									{
#if WITH_EDITOR
										// Make sure transformation is up to date after registration as its possible LevelInstance actor can get unregistered when editing properties
										// through Details panel. In this case the ULevelInstanceComponent might not be able to update the ALevelInstanceEditorInstanceActor transform.
										LevelInstance->GetLevelInstanceComponent()->UpdateEditorInstanceActor();
#endif
										if (LevelInstance->CanExitEdit())
										{
											LevelInstance->ExitEdit();
											// Clear selection in case anything gets selected after applying the changes.
											GEditor->SelectNone(true, true);
										}
									}
									LevelInstance->Destroy();
								}
							}
						}
					}
				}
			});

		FInterchangeReset::ExecuteReset(ResetParameters);
		GEditor->RedrawAllViewports();
	}

	void ExecuteResetScene(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		TArray<UInterchangeSceneImportAsset*> SceneImportAssets = Context->LoadSelectedObjects<UInterchangeSceneImportAsset>();

		for (UInterchangeSceneImportAsset* SceneImportAsset : SceneImportAssets)
		{
			if (SceneImportAsset)
			{
				ExecuteResetOneAsset(SceneImportAsset, SceneImportAsset->AssetImportData->GetFirstFilename());
			}
		}
	}

	void ExecuteReimportOneAsset(UInterchangeSceneImportAsset* Asset, const FString& FilePath)
	{
		using namespace UE::Interchange;

		FScopedSourceData ScopedSourceData(FilePath);
		const UInterchangeSourceData* SourceData = ScopedSourceData.GetSourceData();

		UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
		if (InterchangeManager.CanTranslateSourceData(SourceData))
		{
			FImportAssetParameters ImportAssetParameters;
			ImportAssetParameters.bIsAutomated = GIsAutomationTesting || FApp::IsUnattended() || IsRunningCommandlet() || GIsRunningUnattendedScript;
			ImportAssetParameters.ReimportAsset = Asset;
			ImportAssetParameters.ReimportSourceIndex = INDEX_NONE;
			ImportAssetParameters.ImportLevel = GetOriginalLevel(Asset);

			TTuple<FAssetImportResultRef, FSceneImportResultRef> ImportResult = InterchangeManager.ImportSceneAsync(FString(), SourceData, ImportAssetParameters);

			// TODO: Report if reimport failed
			//return ImportResult;
		}
	}

	void ExecuteReimport(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		TArray<UInterchangeSceneImportAsset*> SceneImportAssets = Context->LoadSelectedObjects<UInterchangeSceneImportAsset>();

		for (UInterchangeSceneImportAsset* SceneImportAsset : SceneImportAssets)
		{
			if (SceneImportAsset)
			{
				ExecuteReimportOneAsset(SceneImportAsset, SceneImportAsset->AssetImportData->GetFirstFilename());
			}
		}
	}

	void ExecuteReimportWithFile(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		TArray<UInterchangeSceneImportAsset*> SceneImportAssets = Context->LoadSelectedObjects<UInterchangeSceneImportAsset>();
		if (SceneImportAssets.Num() != 1 || !SceneImportAssets[0])
		{
			return;
		}

#if WITH_EDITORONLY_DATA
		UInterchangeSceneImportAsset* SceneImportAsset = SceneImportAssets[0];
		if (!SceneImportAsset->AssetImportData)
		{
			return;
		}

		TArray<FString> OpenFilenames = SceneImportAsset->AssetImportData->ExtractFilenames();
		FReimportManager::Instance()->GetNewReimportPath(SceneImportAsset, OpenFilenames);
		if (OpenFilenames.Num() == 1 && !OpenFilenames[0].IsEmpty())
		{
			ExecuteReimportOneAsset(SceneImportAsset, OpenFilenames[0]);
		}
#endif
	}

	bool CanExecuteResetScene(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		TArray<UInterchangeSceneImportAsset*> SceneImportAssets = Context->LoadSelectedObjects<UInterchangeSceneImportAsset>();

		for (UInterchangeSceneImportAsset* SceneImportAsset : SceneImportAssets)
		{
			if (SceneImportAsset && SceneImportAsset->AssetImportData)
			{
				if (SceneImportAsset->AssetImportData->ExtractFilenames().Num() > 0)
				{
					return true;
				}
			}
		}

		return false;
	}

	bool CanExecuteReimport(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		TArray<UInterchangeSceneImportAsset*> SceneImportAssets = Context->LoadSelectedObjects<UInterchangeSceneImportAsset>();

		for (UInterchangeSceneImportAsset* SceneImportAsset : SceneImportAssets)
		{
			if (SceneImportAsset && SceneImportAsset->AssetImportData)
			{
				// TODO: Check that at least one file exists before returning true
				if (SceneImportAsset->AssetImportData->ExtractFilenames().Num() > 0)
				{
					return true;
				}
			}
		}

		return false;
	}

	bool CanExecuteReimportWithFile(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		TArray<UInterchangeSceneImportAsset*> SceneImportAssets = Context->LoadSelectedObjects<UInterchangeSceneImportAsset>();

		if (SceneImportAssets.Num() == 1)
		{
			const UInterchangeSceneImportAsset* SceneImportAsset = SceneImportAssets[0];
			if (SceneImportAsset && SceneImportAsset->AssetImportData)
			{
				return true;
			}
		}

		return false;
	}

	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, [] {
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
			{
				FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
				UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UInterchangeSceneImportAsset::StaticClass());

				if (!Menu->FindSection("Interchange"))
				{
					const FToolMenuInsert MenuInsert(NAME_None, EToolMenuInsertType::First);
					Menu->AddSection("Interchange", LOCTEXT("InterchangeSceneImportAsset_Section", "Interchange"), MenuInsert);
				}
				FToolMenuSection& Section = Menu->FindOrAddSection("Interchange");
				Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
					{
						{
							const TAttribute<FText> Label = LOCTEXT("InterchangeSceneImportAsset_ResetScene", "Reset Scene");
							const TAttribute<FText> ToolTip = LOCTEXT("InterchangeSceneImportAsset_ResetSceneTooltip", "Reset the scene associated with each selected InterchangeSceneImportAsset to original pipeline properties.");
							const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "SourceControl.Actions.Refresh");

							FToolUIAction UIAction;
							UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteResetScene);
							UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanExecuteResetScene);

							InSection.AddMenuEntry("InterchangeSceneImportAsset_ResetScene", Label, ToolTip, Icon, UIAction);
						}
						{
							const TAttribute<FText> Label = LOCTEXT("InterchangeSceneImportAsset_Reimport", "Reimport Scene");
							const TAttribute<FText> ToolTip = LOCTEXT("InterchangeSceneImportAsset_ReimportTooltip", "Reimport the scene associated with each selected InterchangeSceneImportAsset.");
							const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Import");

							FToolUIAction UIAction;
							UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteReimport);
							UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanExecuteReimport);

							InSection.AddMenuEntry("InterchangeSceneImportAsset_Reimport", Label, ToolTip, Icon, UIAction);
						}
						{
							const TAttribute<FText> Label = LOCTEXT("InterchangeSceneImportAsset_ReimportWithFile", "Reimport Scene With File");
							const TAttribute<FText> ToolTip = LOCTEXT("InterchangeSceneImportAsset_ReimportWithFile_Tooltip", "Reimport the scene associated with the selected InterchangeSceneImportAsset using a new file.");
							const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Import");

							FToolUIAction UIAction;
							UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteReimportWithFile);
							UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanExecuteReimportWithFile);

							InSection.AddMenuEntry("InterchangeSceneImportAsset_ReimportWithFile", Label, ToolTip, Icon, UIAction);
						}
					}));
			}));
		});
}

#undef LOCTEXT_NAMESPACE
