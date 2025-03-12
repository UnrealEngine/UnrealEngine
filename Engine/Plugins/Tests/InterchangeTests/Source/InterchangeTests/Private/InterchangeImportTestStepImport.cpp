// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeImportTestStepImport.h"

#include "Dialogs/Dialogs.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "InterchangeImportTestData.h"
#include "InterchangeManager.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeTestsLog.h"
#include "LevelEditorSubsystem.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "ScopedTransaction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeImportTestStepImport)

#define LOCTEXT_NAMESPACE "InterchangeImportTestStepImport"

UInterchangeImportTestStepImport::UInterchangeImportTestStepImport(const FObjectInitializer& InObjectInitializer)
{
	PipelineSettings.ParentTestStep = this;
}

TTuple<UE::Interchange::FAssetImportResultPtr, UE::Interchange::FSceneImportResultPtr> UInterchangeImportTestStepImport::StartStep(FInterchangeImportTestData& Data)
{
	// Empty the destination folder here if requested
	if (bEmptyDestinationFolderPriorToImport)
	{
		for (UObject* AssetObject : Data.ResultObjects)
		{
			UPackage* PackageObject = AssetObject->GetPackage();
			if (!ensure(PackageObject))
			{
				continue;
			}
			// Mark all objects in the package as garbage, and remove the standalone flag, so that GC can remove the temporary asset later
			//Also rename them so we dont found them if we re-import the same file at the same place
			TArray<UObject*> ObjectsInPackage;
			GetObjectsWithPackage(PackageObject, ObjectsInPackage, true);
			for (UObject* ObjectInPackage : ObjectsInPackage)
			{
				//Do not rename actors
				if (!ObjectInPackage->IsA<AActor>())
				{
					const ERenameFlags RenameFlags = REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty;
					ObjectInPackage->Rename(nullptr, nullptr, RenameFlags);
				}
				ObjectInPackage->ClearFlags(RF_Standalone | RF_Public);
				ObjectInPackage->MarkAsGarbage();
			}
		}

		Data.ResultObjects.Empty();
		Data.ImportedAssets.Empty();

		const bool bRequireExists = true;
		const bool bDeleteRecursively = true;
		IFileManager::Get().DeleteDirectory(*Data.DestAssetFilePath, bRequireExists, bDeleteRecursively);

		const bool bAddRecursively = true;
		IFileManager::Get().MakeDirectory(*Data.DestAssetFilePath, bAddRecursively);

		// @todo: Is there a better way of deleting all the files inside a directory without also deleting the directory?
	}

	// Start the Interchange import
	UE::Interchange::FScopedSourceData ScopedSourceData(SourceFile.FilePath);

	FImportAssetParameters Params;
	if (bUseOverridePipelineStack)
	{
		Params.OverridePipelines.Reserve(PipelineStack.Num());
		for (TObjectPtr<UInterchangePipelineBase> Pipeline : PipelineStack)
		{
			Params.OverridePipelines.Add(Pipeline);
		}
	}
	else if (PipelineSettings.CustomPipelines.Num() > 0)
	{
		Params.OverridePipelines.Reserve(PipelineSettings.CustomPipelines.Num());
		for (TObjectPtr<UInterchangePipelineBase> Pipeline : PipelineSettings.CustomPipelines)
		{
			Params.OverridePipelines.Add(Pipeline);
		}
	}
	Params.bIsAutomated = true;

	UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();

	if (bImportIntoLevel)
	{
		// Create transient world to host data from producer
		if (WorldPath.IsValid())
		{
			if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
			{
				LevelEditorSubsystem->LoadLevel(WorldPath.GetAssetPathString());
				Params.ImportLevel = GWorld->GetCurrentLevel();
			}
		}
		else 
		{
			TransientWorld = TStrongObjectPtr<UWorld>(NewObject<UWorld>(GetTransientPackage()));
			TransientWorld->WorldType = EWorldType::EditorPreview;

			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(TransientWorld->WorldType);
			WorldContext.SetCurrentWorld(TransientWorld.Get());

			TransientWorld->InitializeNewWorld(UWorld::InitializationValues()
				.AllowAudioPlayback(false)
				.CreatePhysicsScene(false)
				.RequiresHitProxies(false)
				.CreateNavigation(false)
				.CreateAISystem(false)
				.ShouldSimulatePhysics(false)
				.SetTransactional(false)
			);

			Params.ImportLevel = TransientWorld->GetCurrentLevel();
		}

		return InterchangeManager.ImportSceneAsync(Data.DestAssetPackagePath, ScopedSourceData.GetSourceData(), Params);
	}
	else
	{
		UE::Interchange::FAssetImportResultPtr AssetImportResult = InterchangeManager.ImportAssetAsync(Data.DestAssetPackagePath, ScopedSourceData.GetSourceData(), Params);
		return {AssetImportResult, nullptr};
	}
}

FTestStepResults UInterchangeImportTestStepImport::FinishStep(FInterchangeImportTestData& Data, FAutomationTestBase* CurrentTest)
{
	FTestStepResults Results;

	// If we need to perform a save and fresh reload of everything we imported, do it here
	// Incompatible with bImportIntoLevel for now, since we'd need to patch all references to the assets
	if (bSaveThenReloadImportedAssets && !bImportIntoLevel)
	{
		SaveReloadAssets(Data);
	}

	// Run all the tests
	bool bSuccess = PerformTests(Data, CurrentTest);
	
	// Only keep assets as result objects since the world and its actors are being destroyed
	TArray<UObject*> ResultObjects = MoveTemp(Data.ResultObjects);
	Data.ResultObjects.Reset(ResultObjects.Num());

	for (UObject* Object : ResultObjects)
	{
		if (!Object->IsA<AActor>() && !Object->IsA<UWorld>())
		{
			Data.ResultObjects.Add(Object);
		}
	}

	if (WorldPath.IsValid())
	{
		if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
		{
			LevelEditorSubsystem->LoadLevel(WorldPath.GetAssetPathString());
		}
	}
	else if (TransientWorld)
	{
		// Now delete world
		GEngine->DestroyWorldContext(TransientWorld.Get());
		TransientWorld->DestroyWorld(true);
		TransientWorld.Reset();
	}

	Results.bTestStepSuccess = bSuccess;
	return Results;
}

FString UInterchangeImportTestStepImport::GetContextString() const
{
	return FString(TEXT("Importing ")) + FPaths::GetCleanFilename(SourceFile.FilePath);
}

bool UInterchangeImportTestStepImport::HasScreenshotTest() const
{
	return bImportIntoLevel && WorldPath.IsValid();
}

FInterchangeTestScreenshotParameters UInterchangeImportTestStepImport::GetScreenshotParameters() const
{
	return ScreenshotParameters;
}

TSet<UClass*> UInterchangeImportTestStepImport::GetFocusActorsAllowedClasses() const
{
	TSet<UClass*> ActorClasses;
	for (const TSubclassOf<AActor>& ActorSubclass : FocusActorClasses)
	{
		if (UClass* ActorClass = ActorSubclass.Get())
		{
			ActorClasses.Add(ActorClass);
		}
	}
	return ActorClasses;
}

bool UInterchangeImportTestStepImport::CanEditPipelineSettings() const
{
	if (SourceFile.FilePath.IsEmpty())
	{
		return false;
	}

	if (bUseOverridePipelineStack)
	{
		if (PipelineStack.IsEmpty())
		{
			return false;
		}

		for (const UInterchangePipelineBase* Pipeline : PipelineStack)
		{
			if (!Pipeline)
			{
				return false;
			}
		}
	}

	return true;
}

void UInterchangeImportTestStepImport::EditPipelineSettings()
{
#if WITH_EDITOR
	if (SourceFile.FilePath.IsEmpty())
	{
		return;
	}

	UE::Interchange::FScopedSourceData ScopedSourceData(SourceFile.FilePath);
	UE::Interchange::FScopedTranslator ScopedTranslator(ScopedSourceData.GetSourceData());
	if (!ScopedTranslator.GetTranslator())
	{
		UE_LOG(LogInterchangeTests, Error, TEXT("Cannot import file. The source data is not supported. Try enabling the [%s] extension for Interchange."), *FPaths::GetExtension(ScopedSourceData.GetSourceData()->GetFilename()));
		return;
	}

	const FInterchangeImportSettings& InterchangeImportSettings = FInterchangeProjectSettingsUtils::GetDefaultImportSettings(bImportIntoLevel);
	if (InterchangeImportSettings.PipelineStacks.Num() == 0)
	{
		UE_LOG(LogInterchangeTests, Error, TEXT("Failed to configure pipelines. There is no pipeline stack defined for the content import type."));
		return;
	}

	if (!InterchangeImportSettings.PipelineStacks.Contains(InterchangeImportSettings.DefaultPipelineStack))
	{
		FInterchangeImportSettings& MutableInterchangeImportSettings = FInterchangeProjectSettingsUtils::GetMutableDefaultImportSettings(bImportIntoLevel);
		TArray<FName> Keys;
		MutableInterchangeImportSettings.PipelineStacks.GetKeys(Keys);
		check(Keys.Num() > 0);
		MutableInterchangeImportSettings.DefaultPipelineStack = Keys[0];
	}

	UE::Interchange::FScopedBaseNodeContainer ScopedBaseNodeContainer;

	UInterchangePipelineConfigurationBase* RegisteredPipelineConfiguration = nullptr;
	TSoftClassPtr <UInterchangePipelineConfigurationBase> ImportDialogClass = InterchangeImportSettings.ImportDialogClass;
	if (ImportDialogClass.IsValid())
	{
		UClass* PipelineConfigurationClass = ImportDialogClass.LoadSynchronous();
		if (PipelineConfigurationClass)
		{
			RegisteredPipelineConfiguration = NewObject<UInterchangePipelineConfigurationBase>(GetTransientPackage(), PipelineConfigurationClass, NAME_None, RF_NoFlags);
			if (RegisteredPipelineConfiguration == nullptr)
			{
				UE_LOG(LogInterchangeTests, Error, TEXT("Failed to create a pipeline configuration object."));
				return;
			}
		}
	}

	auto AdjustPipelineSettingForContext = [this, &ScopedBaseNodeContainer](UInterchangePipelineBase* Pipeline)
		{
			EInterchangePipelineContext Context;
			Context = bImportIntoLevel ? EInterchangePipelineContext::SceneImport : EInterchangePipelineContext::AssetImport;
			FInterchangePipelineContextParams ContextParams;
			ContextParams.ContextType = Context;
			ContextParams.BaseNodeContainer = ScopedBaseNodeContainer.GetBaseNodeContainer();
			Pipeline->SetFromReimportOrOverride(bUseOverridePipelineStack);
			Pipeline->AdjustSettingsForContext(ContextParams);
		};

	const bool bCanTranslate = UInterchangeManager::GetInterchangeManager().CanUseTranslator(ScopedTranslator.GetTranslator());
	if (bCanTranslate)
	{
		FScopedSlowTask Progress(2.f, LOCTEXT("TranslatingSourceFile...", "Translating source file..."));
		Progress.MakeDialog();
		Progress.EnterProgressFrame(1.f);

		UInterchangeBaseNodeContainer& BaseNodeContainer = *(ScopedBaseNodeContainer.GetBaseNodeContainer());
		ScopedTranslator.GetTranslator()->SetResultsContainer(NewObject<UInterchangeResultsContainer>(GetTransientPackage(), NAME_None));
		ScopedTranslator.GetTranslator()->Translate(BaseNodeContainer);

		Progress.EnterProgressFrame(1.f);
	}

	const TMap<FName, FInterchangePipelineStack>& DefaultPipelineStacks = InterchangeImportSettings.PipelineStacks;
	TArray<FInterchangeStackInfo> InPipelineStacks;
	TArray<UInterchangePipelineBase*> OutPipelines;

	if (bUseOverridePipelineStack && !PipelineStack.IsEmpty())
	{
		FInterchangeStackInfo& StackInfo = InPipelineStacks.AddDefaulted_GetRef();
		StackInfo.StackName = FName(TEXT("OverridePipelineStack"));
		for (int32 PipelineClassIndex = 0; PipelineClassIndex < PipelineStack.Num(); ++PipelineClassIndex)
		{
			if (UInterchangePipelineBase* GeneratedPipeline = UE::Interchange::GeneratePipelineInstance(PipelineStack[PipelineClassIndex]))
			{
				AdjustPipelineSettingForContext(GeneratedPipeline);
				StackInfo.Pipelines.Add(GeneratedPipeline);
			}
		}

		if (StackInfo.Pipelines.IsEmpty())
		{
			UE_LOG(LogInterchangeTests, Error, TEXT("Failed to configure pipelines. There are no pipelines in the override stack"));
			return;
		}
	}
	else if (PipelineSettings.CustomPipelines.Num() > 0)
	{
		FInterchangeStackInfo& StackInfo = InPipelineStacks.AddDefaulted_GetRef();
		StackInfo.StackName = FName(TEXT("CustomPipelineStack"));
		for (int32 PipelineIndex = 0; PipelineIndex < PipelineSettings.CustomPipelines.Num(); ++PipelineIndex)
		{
			if (UInterchangePipelineBase* GeneratedPipeline = UE::Interchange::GeneratePipelineInstance(PipelineSettings.CustomPipelines[PipelineIndex]))
			{
				AdjustPipelineSettingForContext(GeneratedPipeline);
				StackInfo.Pipelines.Add(GeneratedPipeline);
			}
		}
	}

	for (const TPair<FName, FInterchangePipelineStack>& PipelineStackInfo : DefaultPipelineStacks)
	{
		FName StackName = PipelineStackInfo.Key;
		FInterchangeStackInfo& StackInfo = InPipelineStacks.AddDefaulted_GetRef();
		StackInfo.StackName = StackName;

		const FInterchangePipelineStack& DefPipelineStack = PipelineStackInfo.Value;
		const TArray<FSoftObjectPath>* Pipelines = &DefPipelineStack.Pipelines;

		// If applicable, check to see if a specific pipeline stack is associated with this translator
		for (const FInterchangeTranslatorPipelines& TranslatorPipelines : DefPipelineStack.PerTranslatorPipelines)
		{
			const UClass* TranslatorClass = TranslatorPipelines.Translator.LoadSynchronous();
			if (ScopedTranslator.GetTranslator() && ScopedTranslator.GetTranslator()->IsA(TranslatorClass))
			{
				Pipelines = &TranslatorPipelines.Pipelines;
				break;
			}
		}

		for (int32 PipelineIndex = 0; PipelineIndex < Pipelines->Num(); ++PipelineIndex)
		{
			if (UInterchangePipelineBase* GeneratedPipeline = UE::Interchange::GeneratePipelineInstance((*Pipelines)[PipelineIndex]))
			{
				AdjustPipelineSettingForContext(GeneratedPipeline);
				StackInfo.Pipelines.Add(GeneratedPipeline);
			}
		}
	}

	//Show the dialog, a plugin should have register this dialog. We use a plugin to be able to use editor code when doing UI
	EInterchangePipelineConfigurationDialogResult DialogResult = RegisteredPipelineConfiguration->ScriptedShowTestPlanConfigurationDialog(InPipelineStacks, OutPipelines, ScopedSourceData.GetSourceData(), ScopedTranslator.GetTranslator(), ScopedBaseNodeContainer.GetBaseNodeContainer(), nullptr, bImportIntoLevel);

	if (DialogResult == EInterchangePipelineConfigurationDialogResult::SaveConfig)
	{
		if (bUseOverridePipelineStack)
		{
			FScopedTransaction ScopedTransaction(LOCTEXT("UpdatePipelineSettings", "Update Pipeline Settings"));
			Modify();

			PipelineStack.Empty(OutPipelines.Num());
			for (UInterchangePipelineBase* Pipeline : OutPipelines)
			{
				if (UInterchangePipelineBase* InstancedPipeline = DuplicateObject<UInterchangePipelineBase>(Pipeline, GetOuter()))
				{
					InstancedPipeline->SetFlags(EObjectFlags::RF_Transactional);
					PipelineStack.Add(InstancedPipeline);
				}
			}
		}
		else
		{
			PipelineSettings.UpdatePipelines(OutPipelines);
		}
	}
#endif 
}

void UInterchangeImportTestStepImport::ClearPipelineSettings()
{
#if WITH_EDITOR
	if (bUseOverridePipelineStack)
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("ClearPipelineSettings", "Clear Pipeline Settings"));
		Modify();
		PipelineStack.Empty();
	}
	else
	{
		PipelineSettings.ClearPipelines();
	}
#endif
}

bool UInterchangeImportTestStepImport::ShouldImportIntoLevelChangeRequireMessageBox() const
{
	return !bUseOverridePipelineStack && PipelineSettings.IsUsingModifiedSettings();
}

#if WITH_EDITOR
void UInterchangeImportTestStepImport::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UInterchangeImportTestStepImport, bUseOverridePipelineStack))
	{
		if (bUseOverridePipelineStack && !PipelineSettings.CustomPipelines.IsEmpty())
		{
			FSuppressableWarningDialog::FSetupInfo DialogSetupInfo = FSuppressableWarningDialog::FSetupInfo(
				LOCTEXT("UseOverridePipelinesDialogText", "You are using override pipelines now. This will erase all the previous modifications made to the default pipeline settings."),
				LOCTEXT("UseOverridePipelinesDialogTitle", "Using Override Pipelines"),
				"InterchangeImportTestPlanUseOverridePipelinesWarning");

			DialogSetupInfo.ConfirmText = LOCTEXT("UseOverridePipelinesDialogOptionConfirm", "OK");
			DialogSetupInfo.bDefaultToSuppressInTheFuture = false;
			DialogSetupInfo.CheckBoxText = LOCTEXT("UseOverridePipelinesDialogCheckBoxText", "Don't show this dialog again");
			FSuppressableWarningDialog SuppressableWarningDialog(DialogSetupInfo);
			SuppressableWarningDialog.ShowModal();

			PipelineSettings.ClearPipelines();
		}
	}

	if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UInterchangeImportTestStepImport, bImportIntoLevel))
	{
		if (ShouldImportIntoLevelChangeRequireMessageBox())
		{
			FSuppressableWarningDialog::FSetupInfo DialogSetupInfo = FSuppressableWarningDialog::FSetupInfo(
				LOCTEXT("ImportIntoLevelDialogMessage", "Import type is changed. This will delete all the modifications made.\nNOTE: This change is irreversible.\nDo you still wish to continue? "),
				LOCTEXT("ImportIntoLevelDialogTitle", "Import Type Changed"),
				"InterchangeImportTestPlanImportIntoLevelWarning");

			DialogSetupInfo.ConfirmText = LOCTEXT("ImportIntoLevelDialogOptionConfirm", "Yes");
			DialogSetupInfo.CancelText =  LOCTEXT("ImportIntoLevelDialogOptionCancel", "No");
			DialogSetupInfo.bDefaultToSuppressInTheFuture = false;
			DialogSetupInfo.CheckBoxText = LOCTEXT("ImportIntoLevelDialogCheckBoxText", "Don't show this dialog again");
			FSuppressableWarningDialog SuppressableWarningDialog(DialogSetupInfo);
			FSuppressableWarningDialog::EResult DialogResult = SuppressableWarningDialog.ShowModal();
			if (DialogResult != FSuppressableWarningDialog::Cancel)
			{
				PipelineSettings.ClearPipelines();
			}
			else
			{
				bImportIntoLevel = !bImportIntoLevel;
			}
		}
	}
}
#endif

#undef LOCTEXT_NAMESPACE