// Copyright Epic Games, Inc. All Rights Reserved.


#include "MediaProfileEditor.h"

#include "Engine/TextureRenderTarget2D.h"
#include "LevelEditorViewport.h"
#include "PropertyEditorModule.h"
#include "SMediaProfileDetailsPanel.h"
#include "SMediaProfileSourcesTreeView.h"
#include "CaptureTab/SMediaFrameworkCapture.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/TransactionObjectEvent.h"
#include "Modules/ModuleManager.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Slate/SceneViewport.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "MediaProfileEditor"

const FName FMediaProfileEditor::AppName =  FName(TEXT("MediaProfileEditor"));
const FName FMediaProfileEditor::MediaOutputTabId =  FName(TEXT("MediaOutput"));
const FName FMediaProfileEditor::MediaTreeTabId =  FName(TEXT("MediaTree"));
const FName FMediaProfileEditor::DetailsTabId =  FName(TEXT("Details"));
const FName FMediaProfileEditor::TimecodeTabId =  FName(TEXT("Timecode"));

namespace MediaProfileEditor
{	
	/**
	 * Determines the target size from the media output if desired size is specified, otherwise,
	 * fallback to the default viewport capture resolution.
	 */
	FIntPoint GetTargetSize(UMediaOutput* InMediaOutput)
	{
		const FIntPoint TargetSize = InMediaOutput->GetRequestedSize();
		if (TargetSize != UMediaOutput::RequestCaptureSourceSize)
		{
			return TargetSize;
		}
		
		return GetMutableDefault<UMediaFrameworkMediaCaptureSettings>()->DefaultViewportCaptureSize;
	}
}

/*
 * FMediaFrameworkCaptureLevelEditorViewportClient
 * Like FLevelEditorViewportClient but always use the PlayWorld if available. Do not support bSimulated
 */
class FMediaFrameworkCaptureLevelEditorViewportClient : public FLevelEditorViewportClient
{
private:
	using Super = FLevelEditorViewportClient;

public:
	static TSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient> CreateViewportClientForCapture(const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& InViewportOutputInfo)
	{
		TSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient> NewViewportClient = MakeShared<FMediaFrameworkCaptureLevelEditorViewportClient>(nullptr, InViewportOutputInfo.ViewMode);

		// Preview viewports never be a listener
		NewViewportClient->bSetListenerPosition = false;

		// Default to "game" show flags for camera previews
		NewViewportClient->EngineShowFlags = FEngineShowFlags(ESFIM_Game);
		NewViewportClient->LastEngineShowFlags = FEngineShowFlags(ESFIM_Editor);

		NewViewportClient->ViewportType = LVT_Perspective;
		NewViewportClient->bDrawAxes = false;
		NewViewportClient->bDisableInput = true;
		NewViewportClient->SetAllowCinematicControl(false);
		NewViewportClient->VisibilityDelegate.BindLambda([] {return true; });
		NewViewportClient->AutoSetPIE();
		
		return NewViewportClient;
	}
	
	FMediaFrameworkCaptureLevelEditorViewportClient(const TSharedPtr<SLevelViewport>& InLevelViewport, EViewModeIndex InViewModeIndex)
		: FLevelEditorViewportClient(InLevelViewport)
		, ViewModeIndex(InViewModeIndex)
	{}

	virtual ~FMediaFrameworkCaptureLevelEditorViewportClient() override
	{
		if (GEditor)
		{
			FWorldContext* PIEWorldContext = GEditor->GetPIEWorldContext();
			if (PIEWorldContext)
			{
				RemoveReferenceToWorldContext(*PIEWorldContext);
			}
		}
	}

	virtual UWorld* GetWorld() const override
	{
		if (GEditor->PlayWorld)
		{
			return GEditor->PlayWorld;
		}
		return Super::GetWorld();
	}

	void SetPIE(bool bInIsPIE)
	{
		FWorldContext* PIEWorldContext = GEditor->GetPIEWorldContext();
		if (bInIsPIE)
		{
			if (PIEWorldContext)
			{
				RemoveReferenceToWorldContext(GEditor->GetEditorWorldContext());
				SetReferenceToWorldContext(*PIEWorldContext);
			}
		}
		else
		{
			if (PIEWorldContext)
			{
				RemoveReferenceToWorldContext(*PIEWorldContext);
			}
			SetReferenceToWorldContext(GEditor->GetEditorWorldContext());
		}
		SetViewMode(ViewModeIndex);
		SetRealtime(true);
	}

	void AutoSetPIE()
	{
		if (GEditor->PlayWorld)
		{
			SetPIE(true);
		}
		else
		{
			SetViewMode(ViewModeIndex);
			SetRealtime(true);
		}
	}

private:
	EViewModeIndex ViewModeIndex;
};

TSharedRef<FMediaProfileEditor> FMediaProfileEditor::CreateMediaProfileEditor(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UMediaProfile* InMediaProfile)
{
	TSharedRef<FMediaProfileEditor> NewEditor = MakeShared<FMediaProfileEditor>();
	NewEditor->Initialize(Mode, InitToolkitHost, InMediaProfile);
	return NewEditor;
}

void FMediaProfileEditor::Initialize(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UMediaProfile* InMediaProfile)
{
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseOtherEditors(InMediaProfile, this);
	MediaProfileBeingEdited = InMediaProfile;

	FEditorDelegates::PostPIEStarted.AddSP(this, &FMediaProfileEditor::OnPostPIEStarted);
	FEditorDelegates::PrePIEEnded.AddSP(this, &FMediaProfileEditor::OnPrePIEEnded);
	FEditorDelegates::MapChange.AddSP(this, &FMediaProfileEditor::OnMapChange);
	GEngine->OnLevelActorDeleted().AddSP(this, &FMediaProfileEditor::OnLevelActorsRemoved);
	FEditorDelegates::OnAssetsDeleted.AddSP(this, &FMediaProfileEditor::OnAssetsDeleted);
	FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddSP(this, &FMediaProfileEditor::OnObjectPreEditChange);
	FCoreUObjectDelegates::OnObjectModified.AddSP(this, &FMediaProfileEditor::OnObjectModified);
	
	const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_MediaProfileEditor_Layout")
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
					->SetSizeCoefficient(0.8f)
					->SetHideTabWell(true)
					->AddTab(MediaOutputTabId, ETabState::OpenedTab)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(0.2f)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.4f)
						->AddTab(MediaTreeTabId, ETabState::OpenedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.6f)
						->AddTab(DetailsTabId, ETabState::OpenedTab)
						->AddTab(TimecodeTabId, ETabState::OpenedTab)
					)
				)
			)
		);

	const bool bCreateDefaultStandaloneMenu = true;
	const bool bCreateDefaultToolbar = true;
	InitAssetEditor(Mode, InitToolkitHost, AppName, StandaloneDefaultLayout, bCreateDefaultStandaloneMenu, bCreateDefaultToolbar, InMediaProfile);

	// TODO: Not sure this is the best place for this, but for now, when we open a media profile, automatically make it the active media profile
	IMediaProfileManager::Get().SetCurrentMediaProfile(InMediaProfile);
}

FMediaProfileEditor::~FMediaProfileEditor()
{
	FCoreUObjectDelegates::OnObjectModified.RemoveAll(this);
	FCoreUObjectDelegates::OnPreObjectPropertyChanged.RemoveAll(this);
	FEditorDelegates::OnAssetsDeleted.RemoveAll(this);
	GEngine->OnLevelActorDeleted().RemoveAll(this);
	FEditorDelegates::MapChange.RemoveAll(this);
	FEditorDelegates::PrePIEEnded.RemoveAll(this);
	FEditorDelegates::PostPIEStarted.RemoveAll(this);
	
	StopCapturingAllMediaOutputs();
}

void FMediaProfileEditor::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenuCategory", "Media Profile Editor"));
	
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(MediaOutputTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_MediaOutput))
		.SetDisplayName(LOCTEXT("MediaOutputTabDisplayName", "Media Output"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(MediaTreeTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_MediaTree))
		.SetDisplayName(LOCTEXT("MediaTreeTabDisplayName", "Media"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_Details))
		.SetDisplayName(LOCTEXT("DetailsTabDisplayName", "Details"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

	InTabManager->RegisterTabSpawner(TimecodeTabId, FOnSpawnTab::CreateSP(this, &FMediaProfileEditor::SpawnTab_Timecode))
		.SetDisplayName(LOCTEXT("TimecodeTabDisplayName", "Timecode/Genlock"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FMediaProfileEditor::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(MediaOutputTabId);
	InTabManager->UnregisterTabSpawner(MediaTreeTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
	InTabManager->UnregisterTabSpawner(TimecodeTabId);
}

FName FMediaProfileEditor::GetToolkitFName() const
{
	return FName("MediaProfileEditor");
}

FText FMediaProfileEditor::GetBaseToolkitName() const
{
	return LOCTEXT("MediaProfileEditorLabel", "Media Profile Editor");
}

FText FMediaProfileEditor::GetToolkitName() const
{
	return FText::FromString(MediaProfileBeingEdited->GetName());
}

FText FMediaProfileEditor::GetToolkitToolTipText() const
{
	return FAssetEditorToolkit::GetToolTipTextForObject(MediaProfileBeingEdited);
}

FString FMediaProfileEditor::GetWorldCentricTabPrefix() const
{
	return TEXT("MediaProfileEditor");
}

FLinearColor FMediaProfileEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor::White;
}

bool FMediaProfileEditor::IsMediaOutputCapturing(UMediaOutput* InMediaOutput) const
{
	return LiveCaptures.ContainsByPredicate([InMediaOutput](const FLiveMediaCapture& LiveCapture)
	{
		return LiveCapture.MediaOutput.IsValid() && LiveCapture.MediaOutput.Get() == InMediaOutput;
	});
}

bool FMediaProfileEditor::CanMediaOutputCapture(UMediaOutput* InMediaOutput) const
{
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return false;
	}

	// Return true if there is at least one valid capture configuration for the specified media output
	bool bHasValidCaptureSettings = false;
	for (const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& ViewportOutputInfo : CaptureSettings->ViewportCaptures)
	{
		if (ViewportOutputInfo.MediaOutput != InMediaOutput)
		{
			continue;
		}

		const bool bHasValidCamera = ViewportOutputInfo.LockedActors.ContainsByPredicate([](const TLazyObjectPtr<AActor>& ActorRef)
		{
			return ActorRef.IsValid();
		});
		
		if (bHasValidCamera)
		{
			bHasValidCaptureSettings = true;
			break;
		}
	}
	
	for (const FMediaFrameworkCaptureRenderTargetCameraOutputInfo& RenderTargetOutputInfo : CaptureSettings->RenderTargetCaptures)
	{
		if (RenderTargetOutputInfo.MediaOutput != InMediaOutput)
		{
			continue;
		}

		if (RenderTargetOutputInfo.RenderTarget)
		{
			bHasValidCaptureSettings = true;
			break;
		}
	}

	return bHasValidCaptureSettings;
}

void FMediaProfileEditor::StartCapturingMediaOutput(UMediaOutput* InMediaOutput)
{
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return;
	}

	if (!InMediaOutput)
	{
		return;
	}
	
	bool bStartedCapture = false;
	for (const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& ViewportOutputInfo : CaptureSettings->ViewportCaptures)
	{
		if (ViewportOutputInfo.MediaOutput != InMediaOutput)
		{
			continue;
		}
		
		FLiveMediaCapture NewLiveCapture;
		NewLiveCapture.MediaOutput = InMediaOutput;
		NewLiveCapture.MediaCapture = TStrongObjectPtr(InMediaOutput->CreateMediaCapture());

		if (NewLiveCapture.MediaCapture.IsValid())
		{
			// TODO: Hook this up to a slate widget when the media viewport tab is created
			NewLiveCapture.ViewportClient = FMediaFrameworkCaptureLevelEditorViewportClient::CreateViewportClientForCapture(ViewportOutputInfo);
			NewLiveCapture.Viewport = MakeShared<FSceneViewport>(NewLiveCapture.ViewportClient.Get(), nullptr);
			NewLiveCapture.ViewportClient->Viewport = NewLiveCapture.Viewport.Get();

			const FIntPoint TargetSize = MediaProfileEditor::GetTargetSize(InMediaOutput);
			NewLiveCapture.Viewport->SetFixedViewportSize(TargetSize.X, TargetSize.Y);
			
			if (NewLiveCapture.MediaCapture->CaptureSceneViewport(NewLiveCapture.Viewport, ViewportOutputInfo.CaptureOptions))
			{
				LiveCaptures.Add(NewLiveCapture);
				bStartedCapture = true;
			}
			else
			{
				NewLiveCapture.ViewportClient->Viewport = nullptr;
			}
		}
	}

	for (const FMediaFrameworkCaptureRenderTargetCameraOutputInfo& RenderTargetOutputInfo : CaptureSettings->RenderTargetCaptures)
	{
		if (RenderTargetOutputInfo.MediaOutput != InMediaOutput)
		{
			continue;
		}
		
		FLiveMediaCapture NewLiveCapture;
		NewLiveCapture.MediaOutput = InMediaOutput;
		NewLiveCapture.MediaCapture = TStrongObjectPtr(InMediaOutput->CreateMediaCapture());

		if (NewLiveCapture.MediaCapture.IsValid())
		{
			// TODO: When the media viewport tab is configured, hook up the capture to a widget
			if (NewLiveCapture.MediaCapture->CaptureTextureRenderTarget2D(RenderTargetOutputInfo.RenderTarget.Get(), RenderTargetOutputInfo.CaptureOptions))
			{
				LiveCaptures.Add(NewLiveCapture);
				bStartedCapture = true;
			}
		}
	}

	if (bStartedCapture)
	{
		InMediaOutput->OnOutputModified().AddSP(this, &FMediaProfileEditor::OnMediaOutputModified);
	}
}

void FMediaProfileEditor::StopCapturingMediaOutput(UMediaOutput* InMediaOutput)
{
	for (FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.MediaOutput.Get() != InMediaOutput)
		{
			continue;
		}

		if (Capture.MediaCapture.IsValid())
		{
			Capture.MediaCapture->StopCapture(false);
		}

		if (Capture.MediaOutput.IsValid())
		{
			Capture.MediaOutput->OnOutputModified().RemoveAll(this);
		}

		if (Capture.ViewportClient.IsValid())
		{
			Capture.ViewportClient->Viewport = nullptr;
		}
	}

	LiveCaptures.RemoveAll([InMediaOutput](const FLiveMediaCapture& Capture)
	{
		return Capture.MediaOutput.Get() == InMediaOutput;
	});
}

void FMediaProfileEditor::StopCapturingAllMediaOutputs()
{
	for (FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.MediaCapture.IsValid())
		{
			Capture.MediaCapture->StopCapture(false);
		}

		if (Capture.MediaOutput.IsValid())
		{
			Capture.MediaOutput->OnOutputModified().RemoveAll(this);
		}

		if (Capture.ViewportClient.IsValid())
		{
			Capture.ViewportClient->Viewport = nullptr;
		}
	}

	LiveCaptures.Empty();
}

UMediaFrameworkWorldSettingsAssetUserData* FMediaProfileEditor::FindOrAddMediaFrameworkCaptureSettings()
{
	UMediaFrameworkWorldSettingsAssetUserData* Result = nullptr;

	if (GetDefault<UMediaFrameworkEditorCaptureSettings>()->bSaveCaptureSetingsInWorld)
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext(false).World() : nullptr;
		if (World)
		{
			AWorldSettings* WorldSetting = World ? World->GetWorldSettings() : nullptr;
			if (WorldSetting)
			{
				Result = CastChecked<UMediaFrameworkWorldSettingsAssetUserData>(WorldSetting->GetAssetUserDataOfClass(UMediaFrameworkWorldSettingsAssetUserData::StaticClass()), ECastCheckedType::NullAllowed);

				if (!Result)
				{
					Result = NewObject<UMediaFrameworkWorldSettingsAssetUserData>(WorldSetting);
					WorldSetting->AddAssetUserData(Result);
				}
			}
		}
	}
	else
	{
		Result = GetMutableDefault<UMediaFrameworkEditorCaptureSettings>();
	}

	return Result;
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_MediaOutput(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("MediaOutputTabLabel", "Media Output"))
		[
			SNullWidget::NullWidget
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_MediaTree(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("MediaTreeTabLabel", "Media"))
		[
			SNew(SMediaProfileSourcesTreeView, MediaProfileBeingEdited)
			.OnSelectedMediaItemsChanged(this, &FMediaProfileEditor::OnSelectedMediaItemsChanged)
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_Details(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("DetailsTabLabel", "Details"))
		[
			SAssignNew(DetailsPanel, SMediaProfileDetailsPanel, SharedThis(this), MediaProfileBeingEdited)
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_Timecode(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("TimecodeTabLabel", "Timecode/Genlock"))
		[
			SNullWidget::NullWidget
		];
}

void FMediaProfileEditor::OnSelectedMediaItemsChanged(const TArray<int32>& SelectedMediaSources, const TArray<int32>& SelectedMediaOutputs)
{
	if (!DetailsPanel.IsValid())
	{
		return;
	}

	DetailsPanel->SetSelectedMediaItems(SelectedMediaSources, SelectedMediaOutputs);
}

void FMediaProfileEditor::OnMediaOutputModified(UMediaOutput* InMediaOutput)
{
	if (!GetDefault<UMediaFrameworkEditorCaptureSettings>()->bAutoRestartCaptureOnChange)
	{
		return;
	}
	
	const bool bIsCapturing = LiveCaptures.ContainsByPredicate([InMediaOutput](const FLiveMediaCapture& Capture)
	{
		return Capture.MediaOutput.Get() == InMediaOutput;
	});

	if (!bIsCapturing)
	{
		return;
	}

	StopCapturingMediaOutput(InMediaOutput);
	OutputsToRestartCapture.Add(InMediaOutput);
	
	if (!RestartCapturesTimerHandle.IsValid())
	{
		RestartCapturesTimerHandle = GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateSP(this, &FMediaProfileEditor::OnRestartCapturesNextTick));
	}
}

void FMediaProfileEditor::OnRestartCapturesNextTick()
{
	for (const TWeakObjectPtr<UMediaOutput>& MediaOutput : OutputsToRestartCapture)
	{
		if (MediaOutput.IsValid())
		{
			StartCapturingMediaOutput(MediaOutput.Get());
		}
	}

	OutputsToRestartCapture.Empty();
	RestartCapturesTimerHandle.Invalidate();
}

void FMediaProfileEditor::OnPostPIEStarted(bool bIsSimulating)
{
	for (FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.ViewportClient.IsValid())
		{
			Capture.ViewportClient->SetPIE(true);
		}
	}
}

void FMediaProfileEditor::OnPrePIEEnded(bool bIsSimulating)
{
	for (FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.ViewportClient.IsValid())
		{
			Capture.ViewportClient->SetPIE(false);
		}
	}
}

void FMediaProfileEditor::OnMapChange(uint32 InMapFlags)
{
	// New map might have different capture settings, so stop all captures and notify of settings changes
	StopCapturingAllMediaOutputs();
	OnCaptureSettingsObjectChanged.Broadcast();
}

void FMediaProfileEditor::OnLevelActorsRemoved(AActor* InActor)
{
	if (!LiveCaptures.Num())
	{
		return;
	}
	
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return;
	}
	
	// If the removed actor is referenced by one of the live captures (e.g. a camera in a viewport capture) we need to stop the capture
	for (const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& ViewportOutputInfo : CaptureSettings->ViewportCaptures)
	{
		if (ViewportOutputInfo.LockedActors.Contains(InActor))
		{
			StopCapturingMediaOutput(ViewportOutputInfo.MediaOutput);
		}
	}
}

void FMediaProfileEditor::OnAssetsDeleted(const TArray<UClass*>& DeletedAssetClasses)
{
	if (!LiveCaptures.Num())
	{
		return;
	}
	
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return;
	}

	bool bContainsRenderTargets = DeletedAssetClasses.ContainsByPredicate([](const UClass* Class)
	{
		return Class->IsChildOf<UTextureRenderTarget2D>();
	});
	
	if (bContainsRenderTargets)
	{
		// If the deleted asset is a render target, we need to stop all render target captures in case the deleted render target is used in one of them
		for (const FMediaFrameworkCaptureRenderTargetCameraOutputInfo& RenderTargetOutputInfo : CaptureSettings->RenderTargetCaptures)
		{
			StopCapturingMediaOutput(RenderTargetOutputInfo.MediaOutput);
		}
	}
}

void FMediaProfileEditor::OnObjectPreEditChange(UObject* Object, const FEditPropertyChain& PropertyChain)
{
	// If the capture settings are about to be changed, stop all captures
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (Object == CaptureSettings)
	{
		StopCapturingAllMediaOutputs();
	}
}

void FMediaProfileEditor::OnObjectModified(UObject* Object)
{
	const UMediaFrameworkEditorCaptureSettings* GlobalCaptureSettings = GetDefault<UMediaFrameworkEditorCaptureSettings>();
	if (Object == GlobalCaptureSettings)
	{
		bool bCachedSaveCaptureSetingsInWorld = GlobalCaptureSettings->bSaveCaptureSetingsInWorld;
		
		// Defer invoking the delegate to ensure any modifications to the global settings complete
		GEditor->GetTimerManager()->SetTimerForNextTick([this, bCachedSaveCaptureSetingsInWorld, GlobalCaptureSettings]()
		{
			// If the capture settings object has changed to or from the global settings, invoke the CaptureSettingsObjectChanged delegate
			if (bCachedSaveCaptureSetingsInWorld != GlobalCaptureSettings->bSaveCaptureSetingsInWorld)
			{
				OnCaptureSettingsObjectChanged.Broadcast();
			}
		});
	}
}

#undef LOCTEXT_NAMESPACE
