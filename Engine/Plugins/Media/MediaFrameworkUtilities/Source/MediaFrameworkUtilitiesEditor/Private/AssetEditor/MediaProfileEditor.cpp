// Copyright Epic Games, Inc. All Rights Reserved.


#include "MediaProfileEditor.h"

#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "LevelEditorViewport.h"
#include "PropertyEditorModule.h"
#include "SMediaProfileDetailsPanel.h"
#include "SMediaProfileSourcesTreeView.h"
#include "SMediaProfileViewport.h"
#include "CaptureTab/SMediaFrameworkCapture.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/WorldSettings.h"
#include "Modules/ModuleManager.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Profile/MediaProfileSettings.h"
#include "Slate/SceneViewport.h"
#include "UI/MediaFrameworkUtilitiesEditorStyle.h"
#include "UI/SMediaFrameworkTimecodeGenlockHeader.h"
#include "UI/SMediaFrameworkTimecodeGenlockPanel.h"
#include "Widgets/SViewport.h"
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

FMediaProfileEditor::FViewportCapture::~FViewportCapture()
{
	ViewportClient->Viewport = nullptr;

	ViewportClient.Reset();
	Viewport.Reset();
	ViewportWidget.Reset();
}

FMediaProfileEditor::FActiveEditorViewport::FActiveEditorViewport(const TSharedPtr<FSceneViewport>& InViewport, const TSharedPtr<IAssetViewport>& InViewportInterface)
	: Viewport(InViewport)
	, ViewportInterface(InViewportInterface)
{
	if (InViewportInterface.IsValid())
	{
		FEditorViewportClient& ViewportClient = InViewportInterface->GetAssetViewportClient();

		// Cache the viewport's current settings, then set them to more appropriate settings for recording
		CachedViewportFlags.bRealTime = ViewportClient.IsRealtime();
		CachedViewportFlags.bSetListenerPosition = ViewportClient.bSetListenerPosition;
		CachedViewportFlags.bDrawAxes = ViewportClient.bDrawAxes;
		CachedViewportFlags.bDisableInput = ViewportClient.bDisableInput;
		CachedViewportFlags.bAllowCinematicControl = ViewportClient.AllowsCinematicControl();
		CachedViewportFlags.VisibilityDelegate = ViewportClient.VisibilityDelegate;

		ViewportClient.SetRealtime(true);
		ViewportClient.bSetListenerPosition = false;
		ViewportClient.bDrawAxes = false;
		ViewportClient.SetAllowCinematicControl(false);
		ViewportClient.VisibilityDelegate.BindLambda([] { return true; });
		
		if (UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings())
		{
			// Disable input by default unless we're dynamically resizing the viewport texture as we capture.
			// Note that we originally disable input because click routing is broken when we resize the viewport through media capture at the moment.
			const bool bDisableInput = CaptureSettings->CurrentViewportMediaOutput.CaptureOptions.ResizeMethod != EMediaCaptureResizeMethod::ResizeInRenderPass;
			ViewportClient.bDisableInput = bDisableInput ? true : ViewportClient.bDisableInput;
		}
	}
}

FMediaProfileEditor::FActiveEditorViewport::~FActiveEditorViewport()
{
	TSharedPtr<FSceneViewport> PinnedViewport = Viewport.Pin();
	TSharedPtr<IAssetViewport> PinnedViewportInterface = ViewportInterface.Pin();
	if (PinnedViewportInterface.IsValid() && PinnedViewportInterface->GetSharedActiveViewport() == PinnedViewport)
	{
		FEditorViewportClient& ViewportClient = PinnedViewportInterface->GetAssetViewportClient();

		// Reset settings
		ViewportClient.SetRealtime(CachedViewportFlags.bRealTime);
		ViewportClient.bSetListenerPosition = CachedViewportFlags.bSetListenerPosition;
		ViewportClient.bDrawAxes = CachedViewportFlags.bDrawAxes;
		ViewportClient.bDisableInput = CachedViewportFlags.bDisableInput;
		ViewportClient.SetAllowCinematicControl(CachedViewportFlags.bAllowCinematicControl);
		ViewportClient.VisibilityDelegate = CachedViewportFlags.VisibilityDelegate;
	}
}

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
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FMediaProfileEditor::OnObjectPropertyChanged);
	GEditor->OnLevelViewportClientListChanged().AddSP(this, &FMediaProfileEditor::OnLevelViewportClientListChanged);
	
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

	ExtendToolbar();
	RegenerateMenusAndToolbars();
	
	// TODO: Not sure this is the best place for this, but for now, when we open a media profile, automatically make it the active media profile
	// First, update the media profile settings config to match the media profile's source and output count
	GetMutableDefault<UMediaProfileSettings>()->FillDefaultMediaSourceProxies(InMediaProfile->NumMediaSources(), false);
	GetMutableDefault<UMediaProfileSettings>()->FillDefaultMediaOutputProxies(InMediaProfile->NumMediaOutputs(), false);
	IMediaProfileManager::Get().SetCurrentMediaProfile(InMediaProfile);
}

FMediaProfileEditor::~FMediaProfileEditor()
{
	GEditor->OnLevelViewportClientListChanged().RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectModified.RemoveAll(this);
	FCoreUObjectDelegates::OnPreObjectPropertyChanged.RemoveAll(this);
	FEditorDelegates::OnAssetsDeleted.RemoveAll(this);
	GEngine->OnLevelActorDeleted().RemoveAll(this);
	FEditorDelegates::MapChange.RemoveAll(this);
	FEditorDelegates::PrePIEEnded.RemoveAll(this);
	FEditorDelegates::PostPIEStarted.RemoveAll(this);

	CloseAllMediaSources();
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
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FMediaFrameworkUtilitiesEditorStyle::GetStyleSetName(), TEXT("ToolbarIcon.Timecode")));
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

void FMediaProfileEditor::CloseAllMediaSources()
{
	for (int32 Index = 0; Index < MediaProfileBeingEdited->NumMediaSources(); ++Index)
	{
		UMediaProfilePlaybackManager::FCloseSourceArgs Args;
		Args.Consumer = this;
		
		MediaProfileBeingEdited->GetPlaybackManager()->CloseSourceFromIndex(Index, Args);
	}
}

TSharedPtr<FSceneViewport> FMediaProfileEditor::GetActiveEditorViewport() const
{
	// If there is a live capture of the active editor viewport, return the viewport it is using
	for (const FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.ActiveEditorViewport.IsValid())
		{
			return Capture.ActiveEditorViewport->Viewport.Pin();
		}
	}

	// Otherwise, attempt to find a viewport
	TSharedPtr<FSceneViewport> Viewport;
	TSharedPtr<IAssetViewport> ViewportInterface;
	GetActiveEditorViewportImpl(Viewport, ViewportInterface);
	return Viewport;
}

TSharedPtr<FMediaProfileEditor::FViewportCapture> FMediaProfileEditor::FindOrCreateViewportCapture(UMediaOutput* InMediaOutput)
{
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return nullptr;
	}

	if (!InMediaOutput)
	{
		return nullptr;
	}

	int32 ViewportOutputInfoIndex = CaptureSettings->ViewportCaptures.IndexOfByPredicate([InMediaOutput](const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& ViewportOutputInfo)
	{
		return ViewportOutputInfo.MediaOutput == InMediaOutput;
	});

	if (ViewportOutputInfoIndex == INDEX_NONE)
	{
		return nullptr;
	}

	return FindOrCreateViewportCaptureImpl(ViewportOutputInfoIndex);
}

bool FMediaProfileEditor::IsMediaOutputCapturing(UMediaOutput* InMediaOutput) const
{
	return LiveCaptures.ContainsByPredicate([InMediaOutput](const FLiveMediaCapture& LiveCapture)
	{
		return LiveCapture.MediaOutput.IsValid() && LiveCapture.MediaOutput.Get() == InMediaOutput;
	});
}

TOptional<EMediaCaptureState> FMediaProfileEditor::GetMediaOutputCaptureState(UMediaOutput* InMediaOutput) const
{
	for (const FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.MediaOutput == InMediaOutput)
		{
			return Capture.CaptureState;
		}
	}

	return TOptional<EMediaCaptureState>();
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
	if (CaptureSettings->CurrentViewportMediaOutput.MediaOutput == InMediaOutput)
	{
		//Check to see if there is a valid editor viewport that can be captured from
		TSharedPtr<FSceneViewport> Viewport;
		TSharedPtr<IAssetViewport> ViewportInterface;
		GetActiveEditorViewportImpl(Viewport, ViewportInterface);

		bHasValidCaptureSettings = Viewport.IsValid();
	}
	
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
	if (CaptureSettings->CurrentViewportMediaOutput.MediaOutput == InMediaOutput)
	{
		FLiveMediaCapture NewLiveCapture;
		NewLiveCapture.MediaOutput = InMediaOutput;
		NewLiveCapture.MediaCapture = TStrongObjectPtr(InMediaOutput->CreateMediaCapture());

		if (NewLiveCapture.MediaCapture.IsValid())
		{
			TSharedPtr<FSceneViewport> Viewport;
			TSharedPtr<IAssetViewport> ViewportInterface;
			GetActiveEditorViewportImpl(Viewport, ViewportInterface);

			if (Viewport.IsValid())
			{
				NewLiveCapture.ActiveEditorViewport = MakeShared<FActiveEditorViewport>(Viewport, ViewportInterface);
				if (NewLiveCapture.MediaCapture->CaptureSceneViewport(Viewport, CaptureSettings->CurrentViewportMediaOutput.CaptureOptions))
				{
					NewLiveCapture.CaptureState = NewLiveCapture.MediaCapture->GetState();
					NewLiveCapture.MediaCapture->OnStateChangedNative.AddSP(this, &FMediaProfileEditor::OnMediaCaptureStateChanged, NewLiveCapture.MediaCapture.Get());
					LiveCaptures.Add(NewLiveCapture);
					bStartedCapture = true;
				}
			}
		}
	}
	
	for (int32 Index = 0; Index < CaptureSettings->ViewportCaptures.Num(); ++Index)
	{
		const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& ViewportOutputInfo = CaptureSettings->ViewportCaptures[Index];
		if (ViewportOutputInfo.MediaOutput != InMediaOutput)
		{
			continue;
		}
		
		FLiveMediaCapture NewLiveCapture;
		NewLiveCapture.MediaOutput = InMediaOutput;
		NewLiveCapture.MediaCapture = TStrongObjectPtr(InMediaOutput->CreateMediaCapture());

		if (!NewLiveCapture.MediaCapture.IsValid())
		{
			continue;
		}
		
		NewLiveCapture.ViewportCapture = FindOrCreateViewportCaptureImpl(Index);
		if (!NewLiveCapture.ViewportCapture.IsValid())
		{
			continue;
		}

		if (NewLiveCapture.MediaCapture->CaptureSceneViewport(NewLiveCapture.ViewportCapture->Viewport, ViewportOutputInfo.CaptureOptions))
		{
			NewLiveCapture.CaptureState = NewLiveCapture.MediaCapture->GetState();
			NewLiveCapture.MediaCapture->OnStateChangedNative.AddSP(this, &FMediaProfileEditor::OnMediaCaptureStateChanged, NewLiveCapture.MediaCapture.Get());
			LiveCaptures.Add(NewLiveCapture);
			bStartedCapture = true;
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
			if (NewLiveCapture.MediaCapture->CaptureTextureRenderTarget2D(RenderTargetOutputInfo.RenderTarget.Get(), RenderTargetOutputInfo.CaptureOptions))
			{
				NewLiveCapture.CaptureState = NewLiveCapture.MediaCapture->GetState();
				NewLiveCapture.MediaCapture->OnStateChangedNative.AddSP(this, &FMediaProfileEditor::OnMediaCaptureStateChanged, NewLiveCapture.MediaCapture.Get());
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
	if (!InMediaOutput)
	{
		return;
	}
	
	for (FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (Capture.MediaOutput.Get() != InMediaOutput)
		{
			continue;
		}

		CloseLiveCapture(Capture);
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
		CloseLiveCapture(Capture);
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
			SAssignNew(ViewportPanel, SMediaProfileViewport, SharedThis(this))
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_MediaTree(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("MediaTreeTabLabel", "Media"))
		[
			SNew(SMediaProfileSourcesTreeView, MediaProfileBeingEdited)
			.OnMediaItemDeleted(this, &FMediaProfileEditor::OnMediaItemDeleted)
			.OnSelectedMediaItemsChanged(this, &FMediaProfileEditor::OnSelectedMediaItemsChanged)
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_Details(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("DetailsTabLabel", "Details"))
		[
			SAssignNew(DetailsPanel, SMediaProfileDetailsPanel, SharedThis(this), MediaProfileBeingEdited)
			.OnRefresh(this, &FMediaProfileEditor::RefreshSelectedMediaItems)
		];
}

TSharedRef<SDockTab> FMediaProfileEditor::SpawnTab_Timecode(const FSpawnTabArgs& InArgs)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("TimecodeTabLabel", "TC/Genlock"))
		.ToolTipText(LOCTEXT("TimecodeTabTooltip", "Timecode and Genlock settings"))
		[
			SNew(SMediaFrameworkTimecodeGenlockPanel)
				.MediaProfile(MediaProfileBeingEdited)
		];
}

void FMediaProfileEditor::ExtendToolbar()
{
	TSharedPtr<FExtender> ToolbarExtender = MakeShared<FExtender>();

	ToolbarExtender->AddToolBarExtension(
		"Asset",
		EExtensionHook::After,
		GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& ToolbarBuilder)
		{
			ToolbarBuilder.AddWidget(SAssignNew(TimecodeToolbarEntry, SMediaFrameworkTimecodeGenlockHeader));
		})
	);

	AddToolbarExtender(ToolbarExtender);
}

void FMediaProfileEditor::RefreshSelectedMediaItems(const TArray<int32>& InMediaSources,const TArray<int32>& InMediaOutputs)
{
	if (!IsValid(MediaProfileBeingEdited))
	{
		return;
	}

	for (int32 Index = 0; Index < InMediaSources.Num(); ++Index)
	{
		const int32 SrcIndex = InMediaSources[Index];

		if (MediaProfileBeingEdited->GetPlaybackManager()->IsSourceOpenFromIndex(SrcIndex))
		{
			UMediaProfilePlaybackManager::FCloseSourceArgs Args;
			Args.Consumer = this;
			Args.bForceClose = true;
		
			MediaProfileBeingEdited->GetPlaybackManager()->CloseSourceFromIndex(SrcIndex, Args);
			MediaProfileBeingEdited->GetPlaybackManager()->OpenSourceFromIndex(SrcIndex, this);
		}
	}

	for (int32 Index = 0; Index < InMediaOutputs.Num(); ++Index)
	{
		const int32 OutputIndex = InMediaOutputs[Index];
		if (UMediaOutput* MediaOutput = MediaProfileBeingEdited->GetMediaOutput(OutputIndex))
		{
			if (IsMediaOutputCapturing(MediaOutput))
			{
				StopCapturingMediaOutput(MediaOutput);
				StartCapturingMediaOutput(MediaOutput);
			}
		}
	}
}

void FMediaProfileEditor::OnMediaItemDeleted(UClass* InMediaType, int32 InMediaItemIndex)
{
	if (InMediaType->IsChildOf<UMediaSource>())
	{
		UMediaProfilePlaybackManager::FCloseSourceArgs Args;
		Args.Consumer = this;
		Args.bDestroyMediaPlayer = true;
		Args.bForceClose = true;
		
		MediaProfileBeingEdited->GetPlaybackManager()->CloseSourceFromIndex(InMediaItemIndex, Args);
	}
	else if (InMediaType->IsChildOf<UMediaOutput>())
	{
		StopCapturingMediaOutput(MediaProfileBeingEdited->GetMediaOutput(InMediaItemIndex));
	}

	if (ViewportPanel.IsValid())
	{
		ViewportPanel->ForceClearMediaItem(InMediaType, InMediaItemIndex);
	}
}

void FMediaProfileEditor::OnSelectedMediaItemsChanged(const TArray<int32>& SelectedMediaSources, const TArray<int32>& SelectedMediaOutputs)
{
	if (!DetailsPanel.IsValid())
	{
		return;
	}

	DetailsPanel->SetSelectedMediaItems(SelectedMediaSources, SelectedMediaOutputs);
	ViewportPanel->SetSelectedMediaItems(SelectedMediaSources, SelectedMediaOutputs);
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

void FMediaProfileEditor::OnMediaCaptureStateChanged(UMediaCapture* InMediaCapture)
{
	if (!IsValid(InMediaCapture))
	{
		return;
	}
	
	int32 Index = LiveCaptures.IndexOfByPredicate([InMediaCapture](const FLiveMediaCapture& InLiveCapture)
	{
		return InLiveCapture.MediaCapture.Get() == InMediaCapture;
	});
	
	if (Index == INDEX_NONE)
	{
		return;
	}

	// UMediaCapture automatically transitions from Error to Stopped, but we want to cache the error state
	// and not actually close the capture yet so that the user can be notified that the capture had an error
	EMediaCaptureState CaptureState = InMediaCapture->GetState();
	if (CaptureState == EMediaCaptureState::Stopped)
	{
		if (LiveCaptures[Index].CaptureState != EMediaCaptureState::Error)
		{
			CloseLiveCapture(LiveCaptures[Index]);
			LiveCaptures.RemoveAt(Index);
		}
	}
	else
	{
		LiveCaptures[Index].CaptureState = CaptureState;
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
		if (!Capture.ViewportCapture.IsValid())
		{
			continue;
		}

		TSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient> ViewportClient = StaticCastSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient>(Capture.ViewportCapture->ViewportClient);
		if (ViewportClient.IsValid())
		{
			ViewportClient->SetPIE(true);
		}
	}
}

void FMediaProfileEditor::OnPrePIEEnded(bool bIsSimulating)
{
	for (FLiveMediaCapture& Capture : LiveCaptures)
	{
		if (!Capture.ViewportCapture.IsValid())
		{
			continue;
		}

		TSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient> ViewportClient = StaticCastSharedPtr<FMediaFrameworkCaptureLevelEditorViewportClient>(Capture.ViewportCapture->ViewportClient);
		if (ViewportClient.IsValid())
		{
			ViewportClient->SetPIE(false);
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
		bool bCachedSaveCaptureSettingsInWorld = GlobalCaptureSettings->bSaveCaptureSetingsInWorld;
		
		// Defer invoking the delegate to ensure any modifications to the global settings complete
		GEditor->GetTimerManager()->SetTimerForNextTick([this, bCachedSaveCaptureSettingsInWorld, GlobalCaptureSettings]()
		{
			// If the capture settings object has changed to or from the global settings, invoke the CaptureSettingsObjectChanged delegate
			if (bCachedSaveCaptureSettingsInWorld != GlobalCaptureSettings->bSaveCaptureSetingsInWorld)
			{
				OnCaptureSettingsObjectChanged.Broadcast();
			}
		});
	}
}

void FMediaProfileEditor::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (!IsValid(MediaProfileBeingEdited))
	{
		return;
	}
	
	if (!InObject)
	{
		return;
	}

	if (MediaProfileBeingEdited != InObject)
	{
		if (UMediaSource* MediaSource = Cast<UMediaSource>(InObject))
		{
			const int32 SrcIndex = MediaProfileBeingEdited->FindMediaSourceIndex(MediaSource);
			if (SrcIndex != INDEX_NONE)
			{
				if (MediaProfileBeingEdited->GetPlaybackManager()->IsSourceOpenFromIndex(SrcIndex))
				{
					UMediaProfilePlaybackManager::FCloseSourceArgs Args;
					Args.Consumer = this;
					Args.bForceClose = true;
		
					MediaProfileBeingEdited->GetPlaybackManager()->CloseSourceFromIndex(SrcIndex, Args);
					MediaProfileBeingEdited->GetPlaybackManager()->OpenSourceFromIndex(SrcIndex, this);
				}
			}
		}

		if (UMediaOutput* MediaOutput = Cast<UMediaOutput>(InObject))
		{
			const int32 OutputIndex = MediaProfileBeingEdited->FindMediaOutputIndex(MediaOutput);
			if (OutputIndex != INDEX_NONE)
			{
				if (IsMediaOutputCapturing(MediaOutput))
				{
					StopCapturingMediaOutput(MediaOutput);
					StartCapturingMediaOutput(MediaOutput);
				}
			}
		}
	}	
}

void FMediaProfileEditor::OnLevelViewportClientListChanged()
{
	for (int32 Index = 0; Index < LiveCaptures.Num(); ++Index)
	{
		FLiveMediaCapture& Capture = LiveCaptures[Index];
		if (Capture.ActiveEditorViewport.IsValid())
		{
			bool bStillActive = false;
			if (TSharedPtr<FSceneViewport> PinnedViewport = Capture.ActiveEditorViewport->Viewport.Pin())
			{
				for (FLevelEditorViewportClient* ViewportClient : GEditor->GetLevelViewportClients())
				{
					if (ViewportClient->Viewport == PinnedViewport.Get())
					{
						bStillActive = true;
						break;
					}
				}
			}

			if (!bStillActive)
			{
				CloseLiveCapture(Capture);
				LiveCaptures.RemoveAt(Index--);
			}
		}
	}
}

TSharedPtr<FMediaProfileEditor::FViewportCapture> FMediaProfileEditor::FindOrCreateViewportCaptureImpl(int32 ViewportOutputInfoIndex)
{
	// Take the opportunity to clear any invalid viewport captures from the list
	TArray<int32> ActiveViewportCaptureKeys;
	ActiveViewportCaptures.GetKeys(ActiveViewportCaptureKeys);
	for (int32 ViewportCaptureKey : ActiveViewportCaptureKeys)
	{
		if (!ActiveViewportCaptures[ViewportCaptureKey].IsValid())
		{
			ActiveViewportCaptures.Remove(ViewportCaptureKey);
		}
	}
	
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return nullptr;
	}

	if (!CaptureSettings->ViewportCaptures.IsValidIndex(ViewportOutputInfoIndex))
	{
		return nullptr;
	}
	
	const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& ViewportOutputInfo = CaptureSettings->ViewportCaptures[ViewportOutputInfoIndex];
	if (!ActiveViewportCaptures.Contains(ViewportOutputInfoIndex))
	{
		if (!ViewportOutputInfo.MediaOutput) 
		{
			return nullptr;
		}

		TSharedPtr<FViewportCapture> NewViewportCapture = MakeShared<FViewportCapture>();
		NewViewportCapture->MediaOutput = ViewportOutputInfo.MediaOutput;
		NewViewportCapture->ViewportClient = FMediaFrameworkCaptureLevelEditorViewportClient::CreateViewportClientForCapture(ViewportOutputInfo);

		NewViewportCapture->ViewportWidget = SNew(SViewport)
			.RenderDirectlyToWindow(false)
			.IsEnabled(FSlateApplication::Get().GetNormalExecutionAttribute())
			.EnableGammaCorrection(false)
			.EnableBlending(false);
		
		NewViewportCapture->Viewport = MakeShared<FSceneViewport>(NewViewportCapture->ViewportClient.Get(), NewViewportCapture->ViewportWidget);
		NewViewportCapture->ViewportClient->Viewport = NewViewportCapture->Viewport.Get();
		NewViewportCapture->ViewportWidget->SetViewportInterface(NewViewportCapture->Viewport.ToSharedRef());
		
		ActiveViewportCaptures.Add(ViewportOutputInfoIndex, NewViewportCapture);

		return NewViewportCapture;
	}
	
	return ActiveViewportCaptures[ViewportOutputInfoIndex].Pin();
}

void FMediaProfileEditor::GetActiveEditorViewportImpl(TSharedPtr<FSceneViewport>& OutSceneViewport, TSharedPtr<IAssetViewport>& OutViewportInterface) const
{
	OutSceneViewport = nullptr;
	OutViewportInterface = nullptr;
	
	UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FindOrAddMediaFrameworkCaptureSettings();
	if (!CaptureSettings)
	{
		return;
	}

	if (!IsValid(CaptureSettings->CurrentViewportMediaOutput.MediaOutput))
	{
		return;
	}

	// If there is an active PIE viewport, return it
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::PIE)
		{
			UEditorEngine* EditorEngine = CastChecked<UEditorEngine>(GEngine);
			FSlatePlayInEditorInfo& Info = EditorEngine->SlatePlayInEditorMap.FindChecked(Context.ContextHandle);
			if (Info.SlatePlayInEditorWindowViewport.IsValid())
			{
				OutSceneViewport = Info.SlatePlayInEditorWindowViewport;
			}
		}
	}

	if (OutSceneViewport.IsValid())
	{
		return;
	}
	
	// Find a level editor viewport
	FLevelEditorModule& LevelEditorModule = FModuleManager::Get().GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
	OutViewportInterface = LevelEditorModule.GetFirstActiveViewport();
	OutSceneViewport = OutViewportInterface.IsValid() ? OutViewportInterface->GetSharedActiveViewport() : nullptr;
}

void FMediaProfileEditor::CloseLiveCapture(FLiveMediaCapture& InLiveCapture)
{
	if (InLiveCapture.MediaCapture.IsValid())
	{
		InLiveCapture.MediaCapture->OnStateChangedNative.RemoveAll(this);
		InLiveCapture.MediaCapture->StopCapture(false);
	}

	if (InLiveCapture.MediaOutput.IsValid())
	{
		InLiveCapture.MediaOutput->OnOutputModified().RemoveAll(this);
	}
}

#undef LOCTEXT_NAMESPACE
