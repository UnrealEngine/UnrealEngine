// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "InterchangeEditorModule.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Engine/Engine.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "HAL/IConsoleManager.h"
#include "IMessageLogListing.h"
#include "InterchangeEditorLog.h"
#include "InterchangeFbxAssetImportDataConverter.h"
#include "InterchangeFilePickerBase.h"
#include "InterchangeLevelSequenceFactoryNode.h"
#include "InterchangeManager.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeResetContextMenuExtender.h"
#include "InterchangePipelineSettingsCacheHandler.h"
#include "InterchangeResult.h"
#include "InterchangeSequencerScriptLibrary.h"
#include "InterchangeSourceData.h"
#include "IPackageAutoSaver.h"
#include "LevelEditorSubsystem.h"
#include "LevelSequence.h"
#include "MessageLogModule.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneToolHelpers.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "UnrealEdGlobals.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "InterchangeEditorModule"

DEFINE_LOG_CATEGORY(LogInterchangeEditor);

static bool GInterchangeSyncToBrowser = true;
static FAutoConsoleVariableRef CCvarInterchangeSyncToBrowser(
	TEXT("Interchange.FeatureFlags.Import.SyncToBrowser"),
	GInterchangeSyncToBrowser,
	TEXT("Whether to select the imported assets inside the content browser once the import is done. Disabling this option can prevent the editor from freezing when importing a large number of assets."),
	ECVF_Default);

static bool GInterchangeImportAnimationIntoLevelSequence = false;
static FAutoConsoleVariableRef CCvarInterchangeImportAnimationIntoLevelSequence(
	TEXT("Interchange.FeatureFlags.Import.AnimationIntoLevelSequence"),
	GInterchangeImportAnimationIntoLevelSequence,
	TEXT("Whether Sequencer offers importing animation into the opened sequence through Interchange. When enabled, Sequencer's legacy FBX import entries are replaced with entries that go through Interchange instead, which supports every format that has an Interchange translator."),
	ECVF_Default);

static bool GInterchangeDisableCPUThrottling = true;
static FAutoConsoleVariableRef CCvarInterchangeDisableCPUThrottling(
	TEXT("Interchange.FeatureFlags.Import.DisableCPUThrottling"),
	GInterchangeDisableCPUThrottling,
	TEXT("Whether to prevent the editor from throttling its CPU usage while an Interchange import is in progress. Interchange runs a lot of its import work on the game thread tick, so throttling the editor while it is in the background can make large imports take much longer."),
	ECVF_Default);

namespace UE::Interchange::InterchangeEditorModule
{
	bool ShouldDisableCPUThrottling()
	{
		return GInterchangeDisableCPUThrottling && UInterchangeManager::GetInterchangeManager().IsInterchangeActive();
	}

	// UEditorEngine::PreExit deinitializes the editor subsystems that the import completion callbacks use.
	void FinishImportsBeforeEditorExit()
	{
		if (UInterchangeManager::IsInterchangeImportEnabled())
		{
			const bool bCancel = !IsRunningCommandlet();
			UInterchangeManager::GetInterchangeManager().WaitUntilAllTasksDone(bCancel);
		}
	}

	bool HasErrorsOrWarnings(TStrongObjectPtr<UInterchangeResultsContainer> InResultsContainer)
	{
		for (UInterchangeResult* Result : InResultsContainer->GetResults())
		{
			if (Result->GetResultType() != EInterchangeResultType::Success)
			{
				return true;
			}
		}

		return false;
	}

	void LogErrors(TStrongObjectPtr<UInterchangeResultsContainer> InResultsContainer)
	{
		// Only showing when we have errors or warnings for now
		if (FApp::IsUnattended() || !HasErrorsOrWarnings(InResultsContainer))
		{
			return;
		}

		FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
		TSharedPtr<IMessageLogListing> LogListing = MessageLogModule.GetLogListing(FName("Interchange"));

		if (ensure(LogListing))
		{
			const FText LogListingLabel = NSLOCTEXT("InterchangeImport", "Label", "Interchange Import");
			LogListing->SetLabel(LogListingLabel);

			TArray<TSharedRef<FTokenizedMessage>> TokenizedMessages;
			bool bCurrentImportHasErrors = false;

			for (UInterchangeResult* Result : InResultsContainer->GetResults())
			{
				const EInterchangeResultType ResultType = Result->GetResultType();
				if (ResultType != EInterchangeResultType::Success)
				{
					TokenizedMessages.Add(FTokenizedMessage::Create(ResultType == EInterchangeResultType::Error ? EMessageSeverity::Error : EMessageSeverity::Warning, Result->GetMessageLogText()));
					bCurrentImportHasErrors |= ResultType == EInterchangeResultType::Error;
				}
			}

			// UInterchangeManager::ReleaseAsyncHelper has output logs turned on. To avoid duplication, turning it off here.
			const bool bMirrorToOutputLog = GIsAutomationTesting;
			LogListing->AddMessages(TokenizedMessages, bMirrorToOutputLog);

			if (bCurrentImportHasErrors)
			{
				LogListing->NotifyIfAnyMessages(NSLOCTEXT("Interchange", "LogAndNotify", "There were issues with the import."), EMessageSeverity::Info);
			}
		}
	}

	void ImportStarted()
	{
		// Disable autosaving while the Interchange is in progress.	
		if (GUnrealEd)
		{
			GUnrealEd->GetPackageAutoSaver().SuspendAutoSave();
		}
	}

	void ImportFinished()
	{
		//Reinstate AutoSave
		if (GUnrealEd)
		{
			GUnrealEd->GetPackageAutoSaver().ResumeAutoSave();
		}
	}


	FConsoleVariableSinkHandle AnimationImportFeatureFlagSinkHandle;

	bool PickAnimationFile(FString& OutFilename)
	{
		const UInterchangeProjectSettings* InterchangeProjectSettings = GetDefault<UInterchangeProjectSettings>();

		UClass* FilePickerClass = InterchangeProjectSettings->FilePickerClass.LoadSynchronous();
		if (!FilePickerClass)
		{
			return false;
		}

		UInterchangeFilePickerBase* FilePicker = NewObject<UInterchangeFilePickerBase>(GetTransientPackage(), FilePickerClass, NAME_None, RF_NoFlags);
		if (!FilePicker)
		{
			return false;
		}

		FInterchangeFilePickerParameters Parameters;
		Parameters.bAllowMultipleFiles = false;
		Parameters.bShowAllFactoriesExtension = false;
		Parameters.Title = LOCTEXT("ImportAnimationFilePickerTitle", "Import animation into level sequence from...");

		TArray<FString> Filenames;
		if (!FilePicker->ScriptedFilePickerForTranslatorAssetType(EInterchangeTranslatorAssetType::Animations, Parameters, Filenames) || Filenames.IsEmpty())
		{
			return false;
		}

		OutFilename = Filenames[0];
		return FPaths::FileExists(OutFilename);
	}

	/**
	 * Resolves the object bindings the user selected in Sequencer down to the actors the animation may be bound to.
	 * Bindings that resolve to no object at all are simply absent from the result: a spawnable that is not currently
	 * spawned is the common case, and there is no actor for the animation to go onto until it is.
	 */
	void GatherBindableActors(const FMovieSceneAnimationImportTarget& Target, TArray<AActor*>& OutActors)
	{
		if (Target.ObjectBindings.IsEmpty() || !Target.World || !Target.Sequence)
		{
			return;
		}

		TSharedRef<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState = MovieSceneHelpers::CreateTransientSharedPlaybackState(Target.World, Target.Sequence);
		const UE::UniversalObjectLocator::FResolveParams ResolveParams{Target.World};

		for (const FGuid& ObjectBinding : Target.ObjectBindings)
		{
			TArray<UObject*, TInlineAllocator<1>> BoundObjects;
			Target.Sequence->LocateBoundObjects(ObjectBinding, ResolveParams, SharedPlaybackState, BoundObjects);

			for (UObject* BoundObject : BoundObjects)
			{
				// A component binding still identifies its owning actor, and the factory works in terms of actors
				AActor* Actor = Cast<AActor>(BoundObject);
				if (!Actor && BoundObject)
				{
					Actor = BoundObject->GetTypedOuter<AActor>();
				}

				if (Actor)
				{
					OutActors.AddUnique(Actor);
				}
			}
		}
	}

	enum class EAnimationImportResult
	{
		Imported,
		/** The import ran but wrote nothing, either because nothing matched or because the user cancelled the dialog */
		NothingImported,
		/** None of the object bindings the user picked resolve to an actor, so there is nothing to import onto */
		NothingToImportOnto,
		Failed
	};

	void ShowAnimationImportNotification(EAnimationImportResult Outcome, const FString& Filename, const FString& LevelSequenceName)
	{
		if (FApp::IsUnattended() || UE::IsRunningUnattendedScript() || GIsAutomationTesting)
		{
			return;
		}

		FText Message;
		SNotificationItem::ECompletionState CompletionState = SNotificationItem::CS_Success;
		switch (Outcome)
		{
			case EAnimationImportResult::Imported: // Intended fallthorugh: No need to send a separate toast on an "OK" case
			case EAnimationImportResult::NothingImported:
				return;

			case EAnimationImportResult::NothingToImportOnto:
				Message = FText::Format(
					LOCTEXT(
						"ImportAnimationNothingToImportOnto",
						"None of the selected object bindings of {0} resolve to an actor in the level, so there is nothing to import animation onto."
					),
					FText::FromString(LevelSequenceName)
				);
				CompletionState = SNotificationItem::CS_None;
				break;

			case EAnimationImportResult::Failed:
				Message = FText::Format(
					LOCTEXT("ImportAnimationFailed", "Failed to import animation from {0}."),
					FText::FromString(FPaths::GetCleanFilename(Filename))
				);
				CompletionState = SNotificationItem::CS_Fail;
				break;
		}

		FNotificationInfo Info{Message};
		Info.ExpireDuration = 5.0f;
		FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(CompletionState);
	}

	/** Serves Sequencer's "Import..." entries: picks a file, then imports onto the requested bindings. */
	bool HandleSequencerImportRequest(const FMovieSceneAnimationImportTarget& Target)
	{
		ULevelSequence* TargetLevelSequence = Cast<ULevelSequence>(Target.Sequence);
		UMovieScene* TargetMovieScene = TargetLevelSequence ? TargetLevelSequence->GetMovieScene() : nullptr;
		if (!TargetMovieScene)
		{
			return false;
		}

		TArray<AActor*> BindableActors;
		GatherBindableActors(Target, BindableActors);

		// The bindings the caller listed are what says the import must stay on them. How many of them resolved to an
		// actor says nothing about that: a broken binding or an unspawned spawnable resolves to none, and reading that as
		// "no restriction" would add bindings that were never asked for
		const bool bAllowCreatingBindings = Target.ObjectBindings.IsEmpty();
		constexpr bool bAllowCreatingTracks = true;

		if (!Target.ObjectBindings.IsEmpty() && BindableActors.IsEmpty())
		{
			// With no actor to restrict the import to, it would fall back to matching the source against every binding of
			// the sequence by name, which is not what was asked for. There is also nothing left to import onto anyway
			UE_LOGF(
				LogInterchangeEditor,
				Warning,
				"Cannot import animation onto the %d selected object binding(s) of level sequence %ls because none of them resolve to an actor in the level.",
				Target.ObjectBindings.Num(),
				*TargetLevelSequence->GetName()
			);
			ShowAnimationImportNotification(EAnimationImportResult::NothingToImportOnto, FString{}, TargetLevelSequence->GetName());
			return false;
		}

		FString Filename;
		if (!PickAnimationFile(Filename))
		{
			return false;
		}

		// The equivalent legacy FBX entries let the user review the import options, so we do the same
		constexpr bool bShowImportDialog = true;

		// Adding anything to the sequence regenerates this, which is the only way to tell an import that did nothing
		// apart from one where the user cancelled the options dialog
		const FGuid SignatureBeforeImport = TargetMovieScene->GetSignature();

		const bool bSuccess = UInterchangeSequencerScriptLibrary::ImportAnimationIntoLevelSequence(
			TargetLevelSequence,
			Filename,
			BindableActors,
			EInterchangeLevelSequenceTrackCollision::Replace,
			bAllowCreatingBindings,
			bAllowCreatingTracks,
			bShowImportDialog
		);

		const bool bSequenceChanged = TargetMovieScene->GetSignature() != SignatureBeforeImport;

		EAnimationImportResult Outcome = EAnimationImportResult::Failed;
		if (bSuccess)
		{
			Outcome = bSequenceChanged ? EAnimationImportResult::Imported : EAnimationImportResult::NothingImported;
		}
		ShowAnimationImportNotification(Outcome, Filename, TargetLevelSequence->GetName());

		// This is what tells Sequencer to refresh, which it needs whenever the sequence changed, even if the import failed
		// partway through
		return bSequenceChanged;
	}

	FDelegateHandle AnimationImportDelegateHandle;

	void UnbindAnimationImportHandler()
	{
		FOnImportAnimationIntoSequence& ImportDelegate = MovieSceneToolHelpers::GetImportAnimationIntoSequenceDelegate();
		
		// Only ever unbinds the handler we installed ourselves, leaving one that anything else bound in its place alone
		if (AnimationImportDelegateHandle.IsValid() && ImportDelegate.GetHandle() == AnimationImportDelegateHandle)
		{
			ImportDelegate.Unbind();
		}

		AnimationImportDelegateHandle.Reset();
	}

	void ApplyAnimationImportFeatureFlag()
	{
		FOnImportAnimationIntoSequence& ImportDelegate = MovieSceneToolHelpers::GetImportAnimationIntoSequenceDelegate();

		if (GInterchangeImportAnimationIntoLevelSequence)
		{
			if (!ImportDelegate.IsBound())
			{
				ImportDelegate.BindStatic(&HandleSequencerImportRequest);
				AnimationImportDelegateHandle = ImportDelegate.GetHandle();
			}
		}
		else
		{
			UnbindAnimationImportHandler();
		}
	}

	FConsoleVariableSinkHandle InterchangeResetCVarSinkHandle;
	void HandleInterchangeResetEnabledConsoleVarChanged()
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.InterchangeReset"), false))
		{
			if (CVar->GetBool())
			{
				FInterchangeResetContextMenuExtender::SetupLevelEditorContextMenuExtender();
			}
			else
			{
				FInterchangeResetContextMenuExtender::RemoveLevelEditorContextMenuExtender();
			}
		}
	}

	void ImportedObjectAvailable(TMap<int32, TArray<TObjectPtr<UObject>>> ImportedAssetsPerSourceIndex, TMap<int32, TArray<TObjectPtr<UObject>>> ImportedSceneObjectsPerSourceIndex)
	{
		if (GIsAutomationTesting)
		{
			return;
		}

		bool bHasHiddenActors = false;
		for (const TPair<int32, TArray<TObjectPtr<UObject>>>& SourceIndexSceneObjectsPair : ImportedSceneObjectsPerSourceIndex)
		{
			for (const TObjectPtr<UObject>& SceneObject : SourceIndexSceneObjectsPair.Value)
			{
				if (AActor* Actor = Cast<AActor>(SceneObject.Get()))
				{
					bHasHiddenActors |= Actor->IsHidden();
				}
			}
		}

		if (bHasHiddenActors)
		{
			if (ensure(GEditor))
			{
				if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
				{
					if (!LevelEditorSubsystem->EditorGetGameView())
					{
						FText ShortcutText = FText::GetEmpty();

						const TSharedPtr<FUICommandInfo> ToggleGameViewCommand = FInputBindingManager::Get().FindCommandInContext(TEXT("LevelViewport"), TEXT("ToggleGameView"));
						if (ensure(ToggleGameViewCommand.IsValid()))
						{
							if (FText InputChordText = ToggleGameViewCommand->GetFirstValidChord()->GetInputText(); 
								!InputChordText.IsEmpty())
							{
								ShortcutText = FText::FormatOrdered(LOCTEXT("GameViewShortcutText", ", Shortcut: {0}"), InputChordText);
							}
						}

						FNotificationInfo Info(FText::GetEmpty());
						Info.Text = TAttribute<FText>::CreateLambda([ShortcutText]()
						{
							if (GEditor)
							{
								if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
								{
									if (LevelEditorSubsystem->EditorGetGameView())
									{
										return LOCTEXT("GameViewEnabledLabel", "Game View Enabled");
									}
								}
							}

							return FText::FormatOrdered(
								LOCTEXT("InvisibleActorsMessage", "Interchange imported actors that are invisible that can be visualized in the level viewport using the Game View. [Path: Viewport Toolbar > Perspective > Game View.{0}]"),
								ShortcutText
							);
						});
						Info.ExpireDuration = 6.0f;

						FNotificationButtonInfo EnableGameViewButtonInfo(
							LOCTEXT("EnableGameViewButtonLabel", "Enable Game View"),
							LOCTEXT("EnableGameViewButtonTooltipLabel", "Enables Game View to correctly reflect the visibility states of the actors in the scene."),
							FSimpleDelegate::CreateLambda([]()
							{
								if (GEditor)
								{
									if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
									{
										LevelEditorSubsystem->EditorSetGameView(true);
									}
								}
							}),
							FNotificationButtonInfo::FVisibilityDelegate::CreateLambda([](SNotificationItem::ECompletionState)->EVisibility
							{
								if (GEditor)
								{
									if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
									{
										return	(!LevelEditorSubsystem->EditorGetGameView() ? EVisibility::Visible : EVisibility::Collapsed);
									}
								}
								return EVisibility::Visible;
							}),
							FNotificationButtonInfo::FIsEnabledDelegate::CreateLambda([](SNotificationItem::ECompletionState)->bool
							{
								if(GEditor)
								{ 
									if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
									{
										return !LevelEditorSubsystem->EditorGetGameView();
									}
								}
								return false;
							})
						);
						Info.ButtonDetails.Add(EnableGameViewButtonInfo);
						FSlateNotificationManager::Get().AddNotification(Info);
					}
				}
			}
		}
	}

} //ns UE::Interchange::InterchangeEditorModule

FInterchangeEditorModule& FInterchangeEditorModule::Get()
{
	return FModuleManager::LoadModuleChecked< FInterchangeEditorModule >(INTERCHANGEEDITOR_MODULE_NAME);
}

bool FInterchangeEditorModule::IsAvailable()
{
	return FModuleManager::Get().IsModuleLoaded(INTERCHANGEEDITOR_MODULE_NAME);
}

void FInterchangeEditorModule::StartupModule()
{
	if (IsRunningCookCommandlet())
	{
		return;
	}

	using namespace UE::Interchange;

	auto RegisterItems = [this]()
	{
		FDelegateHandle OnBatchImportCompleteHandle;
		FDelegateHandle OnImportStartedHandle;
		FDelegateHandle OnImportedObjectsAvailableHandle;
		FDelegateHandle OnImportFinishedHandle;
		FDelegateHandle OnSanitizeNameHandle;
		FDelegateHandle ShouldDisableCPUThrottlingHandle;

		UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
		OnBatchImportCompleteHandle = InterchangeManager.OnBatchImportComplete.AddStatic(&InterchangeEditorModule::LogErrors);
		OnImportStartedHandle = InterchangeManager.OnImportStarted.AddStatic(&InterchangeEditorModule::ImportStarted);
		OnImportedObjectsAvailableHandle = InterchangeManager.OnImportedObjectsAvailable.AddStatic(&InterchangeEditorModule::ImportedObjectAvailable);
		OnImportFinishedHandle = InterchangeManager.OnImportFinished.AddStatic(&InterchangeEditorModule::ImportFinished);
		InterchangeManager.RegisterImportDataConverter(UInterchangeFbxAssetImportDataConverter::StaticClass());

		OnSanitizeNameHandle= InterchangeManager.OnSanitizeName.AddLambda([](FString& SanitizeName, const ESanitizeNameTypeFlags NameType)
			{
				//Call the asset tools sanitize
				IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
				AssetTools.SanitizeName(SanitizeName);
			});

		if (GEditor && !IsRunningCommandlet())
		{
			GEditor->ShouldDisableCPUThrottlingDelegates.Add(
				UEditorEngine::FShouldDisableCPUThrottling::CreateStatic(&InterchangeEditorModule::ShouldDisableCPUThrottling)
			);
			ShouldDisableCPUThrottlingHandle = GEditor->ShouldDisableCPUThrottlingDelegates.Last().GetHandle();
		}

		auto UnregisterItems = [
			OnBatchImportCompleteHandle,
			OnImportStartedHandle,
			OnImportedObjectsAvailableHandle,
			OnImportFinishedHandle,
			OnSanitizeNameHandle,
			ShouldDisableCPUThrottlingHandle]()
		{
			UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
			InterchangeManager.OnBatchImportComplete.Remove(OnBatchImportCompleteHandle);
			InterchangeManager.OnImportStarted.Remove(OnImportStartedHandle);
			InterchangeManager.OnImportedObjectsAvailable.Remove(OnImportedObjectsAvailableHandle);
			InterchangeManager.OnImportFinished.Remove(OnImportFinishedHandle);
			InterchangeManager.OnSanitizeName.Remove(OnSanitizeNameHandle);

			if (GEditor && ShouldDisableCPUThrottlingHandle.IsValid())
			{
				GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll(
					[ShouldDisableCPUThrottlingHandle](const UEditorEngine::FShouldDisableCPUThrottling& Delegate)
					{
						return Delegate.GetHandle() == ShouldDisableCPUThrottlingHandle;
					}
				);
			}
		};

		InterchangeManager.OnPreDestroyInterchangeManager.AddLambda(UnregisterItems);
		FInterchangePipelineSettingsCacheHandler::InitializeCacheHandler();

		{
			using namespace UE::Interchange::InterchangeEditorModule;
			// Register a Console Variable sink to monitor changes in Interchange.FeatureFlags.InterchangeReset
			InterchangeResetCVarSinkHandle = IConsoleManager::Get().RegisterConsoleVariableSink_Handle(FConsoleCommandDelegate::CreateStatic(&HandleInterchangeResetEnabledConsoleVarChanged));
		}
	};

	if (GEngine)
	{
		RegisterItems();
	}
	else
	{
		FCoreDelegates::GetOnPostEngineInit().AddLambda(RegisterItems);
	}

	FInterchangeResetContextMenuExtender::SetupLevelEditorContextMenuExtender();
	FCoreDelegates::OnPreExit.AddStatic(FInterchangePipelineSettingsCacheHandler::ShutdownCacheHandler);
	FEditorDelegates::OnEditorPreExit.AddStatic(&InterchangeEditorModule::FinishImportsBeforeEditorExit);

	RegisterSequencerAnimationImport();
}

void FInterchangeEditorModule::ShutdownModule()
{
	UnregisterSequencerAnimationImport();

	FInterchangeResetContextMenuExtender::RemoveLevelEditorContextMenuExtender();

	{
		using namespace UE::Interchange::InterchangeEditorModule;
		IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(InterchangeResetCVarSinkHandle);
	}
}

void FInterchangeEditorModule::RegisterSequencerAnimationImport()
{
	using namespace UE::Interchange::InterchangeEditorModule;

	AnimationImportFeatureFlagSinkHandle = IConsoleManager::Get().RegisterConsoleVariableSink_Handle(
		FConsoleCommandDelegate::CreateStatic(&ApplyAnimationImportFeatureFlag)
	);
	ApplyAnimationImportFeatureFlag();
}

void FInterchangeEditorModule::UnregisterSequencerAnimationImport()
{
	using namespace UE::Interchange::InterchangeEditorModule;

	IConsoleManager::Get().UnregisterConsoleVariableSink_Handle(AnimationImportFeatureFlagSinkHandle);
	UnbindAnimationImportHandler();
}

IMPLEMENT_MODULE(FInterchangeEditorModule, InterchangeEditor)

#undef LOCTEXT_NAMESPACE // "InterchangeEditorModule"

