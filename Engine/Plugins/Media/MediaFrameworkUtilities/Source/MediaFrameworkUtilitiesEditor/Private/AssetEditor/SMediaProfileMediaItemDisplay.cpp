// Copyright Epic Games, Inc. All Rights Reserved.


#include "SMediaProfileMediaItemDisplay.h"

#include "LevelEditorViewport.h"
#include "MediaFrameworkWorldSettingsAssetUserData.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "ShowFlagMenuCommands.h"
#include "CaptureTab/SMediaFrameworkCapture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Slate/SceneViewport.h"
#include "UI/MediaFrameworkUtilitiesEditorStyle.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "Widgets/SMediaImage.h"
#include "Widgets/SViewport.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMediaProfileMediaItemDisplay"

void SMediaProfileMediaSourceDisplay::Construct(const FArguments& InArgs, const TSharedPtr<SMediaProfileViewport>& InOwningViewport)
{
	SMediaProfileMediaItemDisplayBase::FArguments BaseArgs;
	BaseArgs.MediaProfileEditor(InArgs._MediaProfileEditor);
	BaseArgs.PanelIndex(InArgs._PanelIndex);
	BaseArgs.MediaItemIndex(InArgs._MediaItemIndex);
	SMediaProfileMediaItemDisplayBase::Construct(BaseArgs, InOwningViewport);

	Overlay->AddSlot()
	.HAlign(HAlign_Left)
	.VAlign(VAlign_Bottom)
	.Padding(16.0f)
	[
		SNew(SHorizontalBox)

		+SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 16.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(this, &SMediaProfileMediaSourceDisplay::GetTimeDurationText)
		]

		+SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &SMediaProfileMediaSourceDisplay::GetFramerateText)
		]
	];
}

void SMediaProfileMediaSourceDisplay::ConfigureMediaImage()
{
	UMediaSource* MediaSource = GetMediaItem();
	if (!MediaSource)
	{
		MediaImageContainer->SetContent(
			SNew(SBorder)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.BorderImage(FAppStyle::GetBrush("NoBorder"))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("MediaSourceNotConfiguredLabel", "Media Source not configured"))
			]);
		return;
	}

	UMediaProfile* MediaProfile = GetMediaProfile();
	if (!MediaProfile)
	{
		MediaImageContainer->SetContent(SNullWidget::NullWidget);
		return;
	}
	
	// Open the media source, registering the media profile editor as a consumer
	UMediaTexture* MediaTexture = MediaProfile->GetPlaybackManager()->OpenSourceFromIndex(MediaItemIndex, MediaProfileEditor.Pin().Get());

	if (!MediaTexture)
	{
		MediaImageContainer->SetContent(
			SNew(SBorder)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.BorderImage(FAppStyle::GetBrush("NoBorder"))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("CouldNotPlayMediaSourceLabel", "Could not play Media Source"))
			]);
		return;
	}

	const FVector2D TextureSize = FVector2D(MediaTexture->GetSurfaceWidth(), MediaTexture->GetSurfaceHeight());
	MediaImageContainer->SetContent(
		SNew(SBox)
		.MinAspectRatio(this, &SMediaProfileMediaSourceDisplay::GetSourceAspectRatio)
		.MaxAspectRatio(this, &SMediaProfileMediaSourceDisplay::GetSourceAspectRatio)
		[
			SNew(SMediaImage, MediaTexture)
			.BrushImageSize(TextureSize)
		]);
}

UMediaSource* SMediaProfileMediaSourceDisplay::GetMediaItem() const
{
	UMediaProfile* MediaProfile = GetMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}

	return MediaProfile->GetMediaSource(MediaItemIndex);
}

FText SMediaProfileMediaSourceDisplay::GetMediaItemLabel() const
{
	UMediaProfile* MediaProfile = GetMediaProfile();
	if (!MediaProfile)
	{
		return FText::GetEmpty();
	}

	return FText::FromString(MediaProfile->GetLabelForMediaSource(MediaItemIndex));
}

FText SMediaProfileMediaSourceDisplay::GetBaseMediaTypeLabel() const
{
	return LOCTEXT("MediaSourceBaseTypeLabel", "Media Source");
}

UMediaTexture* SMediaProfileMediaSourceDisplay::GetMediaTexture() const
{
	UMediaProfile* MediaProfile = GetMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	return MediaProfile->GetPlaybackManager()->GetSourceMediaTextureFromIndex(MediaItemIndex);
}

FVector2D SMediaProfileMediaSourceDisplay::GetSourceImageSize() const
{
	if (UMediaTexture* MediaTexture = GetMediaTexture())
	{
		return FVector2D(MediaTexture->GetSurfaceWidth(), MediaTexture->GetSurfaceHeight());
	}

	return FVector2D::ZeroVector;
}

FOptionalSize SMediaProfileMediaSourceDisplay::GetSourceAspectRatio() const
{
	const FVector2D ImageSize = GetSourceImageSize();
	return (ImageSize.X > 0 && ImageSize.Y > 0) ? FOptionalSize(ImageSize.X / ImageSize.Y) : FOptionalSize();
}

FText SMediaProfileMediaSourceDisplay::GetTimeDurationText() const
{
	UMediaTexture* MediaTexture = GetMediaTexture();
	if (!MediaTexture)
	{
		return FText::GetEmpty();
	}

	UMediaPlayer* MediaPlayer = MediaTexture->GetMediaPlayer();
	if (!MediaPlayer)
	{
		return FText::GetEmpty();
	}

	FTimespan Time = MediaPlayer->GetTime();
	FTimespan Duration = MediaPlayer->GetDuration();

	return FText::Format(LOCTEXT("MediaSourceTimeDurationFormat", "{0} / {1}"),
		FText::FromString(Time.ToString(TEXT("%h:%m:%s.%f"))),
		Duration == Duration.MaxValue() ? LOCTEXT("InfinitySymbol", "\u221E") : FText::FromString(Duration.ToString(TEXT("%h:%m:%s.%f"))));
}

FText SMediaProfileMediaSourceDisplay::GetFramerateText() const
{
	UMediaTexture* MediaTexture = GetMediaTexture();
	if (!MediaTexture)
	{
		return FText::GetEmpty();
	}

	UMediaPlayer* MediaPlayer = MediaTexture->GetMediaPlayer();
	if (!MediaPlayer)
	{
		return FText::GetEmpty();
	}
	
	return FText::Format(LOCTEXT("MediaSourceFramerateFormat", "{0} fps"), MediaPlayer->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE));
}

/** Widget to display a viewport media capture output */
class SMediaCaptureViewportImage : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMediaCaptureViewportImage) {}
		SLATE_ATTRIBUTE(bool, IsCapturing)
	SLATE_END_ARGS()

	virtual ~SMediaCaptureViewportImage() override
	{
		FEditorDelegates::PrePIEEnded.RemoveAll(this);
		FEditorDelegates::PostPIEStarted.RemoveAll(this);
	}
	
	void Construct(const FArguments& InArgs, const TSharedPtr<FMediaProfileEditor::FViewportCapture> InViewportCapture, const TArray<TLazyObjectPtr<AActor>>& InLockedActors)
	{
		IsCapturing = InArgs._IsCapturing;
		ViewportCapture = InViewportCapture;

		FEditorDelegates::PostPIEStarted.AddSP(this, &SMediaCaptureViewportImage::OnPostPIEStarted);
		FEditorDelegates::PrePIEEnded.AddSP(this, &SMediaCaptureViewportImage::OnPrePIEEnded);
		
		TSharedPtr<SWidget> Content;
		if (InViewportCapture.IsValid() && InViewportCapture->ViewportWidget.IsValid())
		{
			Content = InViewportCapture->ViewportWidget;
		}
		else
		{
			Content = SNew(SBorder)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.BorderImage(FAppStyle::GetBrush("NoBorder"))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ViewportNotConfiguredLabel", "Viewport output not configured for Media Output Capture"))
				];
		}
		
		ChildSlot
		[
			SNew(SOverlay)

			+SOverlay::Slot()
			[
				Content.ToSharedRef()
			]
			
			+SOverlay::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Top)
			.Padding(16)
			[
				SNew(SHorizontalBox)

				+SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SImage).Image(this, &SMediaCaptureViewportImage::GetLiveCaptureIcon)
				]

				+SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(this, &SMediaCaptureViewportImage::GetLiveCaptureText)
				]
			]
		];

		Refresh(InLockedActors);
	}

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
	{
		if (PendingViewportSizeChange.IsSet() && ViewportCapture.IsValid())
		{
			const FIntPoint Size = PendingViewportSizeChange.GetValue();
			ViewportCapture->Viewport->SetFixedViewportSize(Size.X, Size.Y);
			PendingViewportSizeChange.Reset();
		}
	}
	
	/** Updates the display if the capture's locked actors have been changed */
	void Refresh(const TArray<TLazyObjectPtr<AActor>>& InLockedActors)
	{
		LockedActors.Empty();
		LockedActors.Reserve(InLockedActors.Num());
		for (const TLazyObjectPtr<AActor>& ActorRef : InLockedActors)
		{
			AActor* Actor = ActorRef.Get();
			if (Actor)
			{
				LockedActors.Add(Actor);
			}
		}

		if (LockedActors.Num())
		{
			SetLockedActor(0);
		}
		else
		{
			SetLockedActor(INDEX_NONE);
		}
	}

	/** Sets the actor that functions as the camera for the viewport capture */
	void SetLockedActor(int32 InLockedActorIndex)
	{
		CurrentLockedActor = InLockedActorIndex;

		if (!ViewportCapture.IsValid() || !ViewportCapture->ViewportClient.IsValid())
		{
			return;
		}

		AActor* ActorToLockTo = nullptr;
		if (LockedActors.IsValidIndex(CurrentLockedActor))
		{
			AActor* Actor = LockedActors[CurrentLockedActor].Get();
			ActorToLockTo = Actor;
			
			// If we are in PIE and the locked actor is not, find its PIE counterpart to lock to
			if (GEditor->PlayWorld)
			{
				const bool bIsAlreadyPIEActor = Actor->GetOutermost()->HasAnyPackageFlags(PKG_PlayInEditor);
				if (!bIsAlreadyPIEActor)
				{
					ActorToLockTo = EditorUtilities::GetSimWorldCounterpartActor(Actor);
				}
			}
		}

		ViewportCapture->ViewportClient->SetActorLock(ActorToLockTo);
	}

	/** Queues up a desired viewport size that will be set on the next tick */
	void QueueViewportSizeChange(FIntPoint InDesiredViewportSize)
	{
		PendingViewportSizeChange = InDesiredViewportSize;
	}
	
private:
	const FSlateBrush* GetLiveCaptureIcon() const
	{
		bool bIsCapturing = IsCapturing.Get(false);
		return bIsCapturing ? FMediaFrameworkUtilitiesEditorStyle::Get().GetBrush("MediaCapture.Capture") : FAppStyle::GetBrush("Icons.Toolbar.Stop");
	}
	
	FText GetLiveCaptureText() const
	{
		bool bIsCapturing = IsCapturing.Get(false);
		return bIsCapturing ? LOCTEXT("CapturingLabel", "Capturing") : LOCTEXT("NotCapturingLabel", "Not Capturing");
	}

	/** Raised when Play-in-Editor is started */
	void OnPostPIEStarted(bool bIsSimulating)
	{
		SetLockedActor(CurrentLockedActor);
	}

	/** Raised when Play-in-Editor is ended */
	void OnPrePIEEnded(bool bIsSimulating)
	{
		SetLockedActor(CurrentLockedActor);
	}
	
private:
	/** The viewport capture that contains the viewport client and viewport widgets to display */
	TSharedPtr<FMediaProfileEditor::FViewportCapture> ViewportCapture;

	/** Command list that manages the show flags for the viewport capture */
	TSharedPtr<FUICommandList> ShowFlagsCommandList;

	/** List of actors that can function as cameras for the viewport capture */
	TArray<TWeakObjectPtr<AActor>> LockedActors;

	/** The current locked actor that functions as the camera. */
	int32 CurrentLockedActor = INDEX_NONE;

	/** Attribute for querying if the viewport capture is currently actively being captured */
	TAttribute<bool> IsCapturing;

	/**
	 * To manually set the viewport size on the capture, we need the SViewport widget to be fully in the slate hierarchy
	 * (as FSceneViewport needs to be able to find an SWindow from SViewport), so this optional stores any pending size change
	 * that should be applied on the next tick of the widget, which by then should be properly in the window hierarchy
	 */
	TOptional<FIntPoint> PendingViewportSizeChange;
};

/** Widget to display a render target media capture output */
class SMediaCaptureRenderTargetImage : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMediaCaptureRenderTargetImage) {}
		SLATE_ATTRIBUTE(bool, IsCapturing)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UTextureRenderTarget2D* InRenderTarget)
	{
		IsCapturing = InArgs._IsCapturing;
		
		ChildSlot
		[
			SNew(SOverlay)

			+SOverlay::Slot()
			[
				SAssignNew(Container, SBox)
			]

			+SOverlay::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Top)
			.Padding(16)
			[
				SNew(SHorizontalBox)

				+SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SImage).Image(this, &SMediaCaptureRenderTargetImage::GetLiveCaptureIcon)
				]

				+SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(this, &SMediaCaptureRenderTargetImage::GetLiveCaptureText)
				]
			]
		];

		Refresh(InRenderTarget);
	}

	/** Updates the display if the capture's render target has been changed */
	void Refresh(UTextureRenderTarget2D* InRenderTarget)
	{
		if (RenderTarget.IsValid() && RenderTarget.Get() == InRenderTarget)
		{
			return;
		}

		RenderTarget = InRenderTarget;
		if (InRenderTarget)
		{
			Container->SetContent
			(
				SNew(SMediaImage, InRenderTarget)
			);
		}
		else
		{
			Container->SetContent
			(
				SNew(SBorder)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.BorderImage(FAppStyle::GetBrush("NoBorder"))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NoRenderTargetLabel", "No Render Target set for Media Output Capture"))
				]
			);
		}
	}

private:
	const FSlateBrush* GetLiveCaptureIcon() const
	{
		bool bIsCapturing = IsCapturing.Get(false);
		return bIsCapturing ? FMediaFrameworkUtilitiesEditorStyle::Get().GetBrush("MediaCapture.Capture") : FAppStyle::GetBrush("Icons.Toolbar.Stop");
	}
	
	FText GetLiveCaptureText() const
	{
		bool bIsCapturing = IsCapturing.Get(false);
		return bIsCapturing ? LOCTEXT("CapturingLabel", "Capturing") : LOCTEXT("NotCapturingLabel", "Not Capturing");
	}
	
private:
	/** Widget that contains the render target output widget */
	TSharedPtr<SBox> Container;

	/** The render target being used by the capture */
	TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
	
	/** Attribute for querying if the viewport capture is currently actively being captured */
	TAttribute<bool> IsCapturing;
};

void SMediaProfileMediaOutputDisplay::Construct(const FArguments& InArgs, const TSharedPtr<SMediaProfileViewport>& InOwningViewport)
{
	ShowFlagsCommandList = MakeShared<FUICommandList>();
	
	SMediaProfileMediaItemDisplayBase::FArguments BaseArgs;
	BaseArgs.MediaProfileEditor(InArgs._MediaProfileEditor);
	BaseArgs.PanelIndex(InArgs._PanelIndex);
	BaseArgs.MediaItemIndex(InArgs._MediaItemIndex);
	SMediaProfileMediaItemDisplayBase::Construct(BaseArgs, InOwningViewport);

	if (MediaProfileEditor.IsValid())
	{
		MediaProfileEditor.Pin()->GetOnCaptureMethodChanged().AddSP(this, &SMediaProfileMediaOutputDisplay::OnCaptureMethodChanged);
	}
}

SMediaProfileMediaOutputDisplay::~SMediaProfileMediaOutputDisplay()
{
	if (MediaProfileEditor.IsValid())
	{
		MediaProfileEditor.Pin()->GetOnCaptureMethodChanged().RemoveAll(this);
	}
}

void SMediaProfileMediaOutputDisplay::ConfigureMediaImage()
{
	ImageWidget.Reset();
	ViewportOutputInfoIndex = INDEX_NONE;
	RenderTargetOutputInfoIndex = INDEX_NONE;

	// Clear out all commands that have been bound to any viewport clients from viewport captures
	for (const FShowFlagMenuCommands::FShowFlagCommand& FlagCommand : FShowFlagMenuCommands::Get().GetCommands())
	{
		ShowFlagsCommandList->UnmapAction(FlagCommand.ShowMenuItem);
	}
	bDisplayShowFlags = false;
	
	UMediaOutput* MediaOutput = GetMediaItem();
	if (!MediaOutput)
	{
		MediaImageContainer->SetContent(
			SNew(SBorder)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.BorderImage(FAppStyle::GetBrush("NoBorder"))
			[
				SNew(STextBlock).Text(LOCTEXT("MediaOutputNotConfiguredLabel", "Media Output not configured"))
			]);
		return;
	}
	
	if (UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = FMediaProfileEditor::FindOrAddMediaFrameworkCaptureSettings())
	{
		ViewportOutputInfoIndex = CaptureSettings->ViewportCaptures.IndexOfByPredicate(
		[MediaOutput](const FMediaFrameworkCaptureCameraViewportCameraOutputInfo& OutputInfo)
			{
				return OutputInfo.MediaOutput == MediaOutput;
			});
		
		if (ViewportOutputInfoIndex != INDEX_NONE)
		{
			TSharedPtr<FMediaProfileEditor::FViewportCapture> ViewportCapture = MediaProfileEditor.IsValid() ? MediaProfileEditor.Pin()->FindOrCreateViewportCapture(GetMediaItem()) : nullptr;
			if (ViewportCapture.IsValid())
			{
				FIntPoint TargetSize = MediaOutput->GetRequestedSize();
				if (TargetSize == UMediaOutput::RequestCaptureSourceSize)
				{
					TargetSize = GetMutableDefault<UMediaFrameworkMediaCaptureSettings>()->DefaultViewportCaptureSize;
				}

				const float AspectRatio = (TargetSize.X > 0 && TargetSize.Y > 0) ? (float)TargetSize.X / (float)TargetSize.Y : 1.77777777f;

				TSharedPtr<SMediaCaptureViewportImage> ViewportImage;
				MediaImageContainer->SetContent(
					SNew(SBox)
					.MinAspectRatio(AspectRatio)
					.MaxAspectRatio(AspectRatio)
					[
						SAssignNew(ViewportImage, SMediaCaptureViewportImage, ViewportCapture, CaptureSettings->ViewportCaptures[ViewportOutputInfoIndex].LockedActors)
						.IsCapturing(this, &SMediaProfileMediaOutputDisplay::IsCapturingMediaOutput)
					]
				);

				ViewportImage->QueueViewportSizeChange(TargetSize);
				ImageWidget = ViewportImage;
				
				FShowFlagMenuCommands::Get().BindCommands(*ShowFlagsCommandList.Get(), ViewportCapture->ViewportClient);
				bDisplayShowFlags = true;
				return;
			}
		}

		RenderTargetOutputInfoIndex = CaptureSettings->RenderTargetCaptures.IndexOfByPredicate(
		[MediaOutput](const FMediaFrameworkCaptureRenderTargetCameraOutputInfo& OutputInfo)
			{
				return OutputInfo.MediaOutput == MediaOutput;
			});

		if (RenderTargetOutputInfoIndex != INDEX_NONE)
		{
			FIntPoint TargetSize = MediaOutput->GetRequestedSize();
			if (TargetSize == UMediaOutput::RequestCaptureSourceSize)
			{
				TargetSize = GetMutableDefault<UMediaFrameworkMediaCaptureSettings>()->DefaultViewportCaptureSize;
			}

			const float AspectRatio = (TargetSize.X > 0 && TargetSize.Y > 0) ? (float)TargetSize.X / (float)TargetSize.Y : 1.77777777f;
			MediaImageContainer->SetContent(
				SNew(SBox)
				.MinAspectRatio(AspectRatio)
				.MaxAspectRatio(AspectRatio)
				[
					SAssignNew(ImageWidget, SMediaCaptureRenderTargetImage, CaptureSettings->RenderTargetCaptures[RenderTargetOutputInfoIndex].RenderTarget)
					.IsCapturing(this, &SMediaProfileMediaOutputDisplay::IsCapturingMediaOutput)
				]
			);
			return;
		}
	}

	MediaImageContainer->SetContent(
		SNew(SBorder)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.BorderImage(FAppStyle::GetBrush("NoBorder"))
		[
			SNew(STextBlock).Text(LOCTEXT("MediaCaptureNotConfiguredLabel", "Media capture not configured"))
		]);
}

UMediaOutput* SMediaProfileMediaOutputDisplay::GetMediaItem() const
{
	UMediaProfile* MediaProfile = GetMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}

	return MediaProfile->GetMediaOutput(MediaItemIndex); 
}

FText SMediaProfileMediaOutputDisplay::GetMediaItemLabel() const
{
	UMediaProfile* MediaProfile = GetMediaProfile();
	if (!MediaProfile)
	{
		return FText::GetEmpty();
	}

	return FText::FromString(MediaProfile->GetLabelForMediaOutput(MediaItemIndex));
}

FText SMediaProfileMediaOutputDisplay::GetBaseMediaTypeLabel() const
{
	return LOCTEXT("MediaOutputBaseTypeLabel", "Media Output");
}

void SMediaProfileMediaOutputDisplay::AddToolbarEntries(FToolMenuSection& Section)
{
	FToolMenuEntry& ShowSubmenuEntry = Section.AddEntry(UE::UnrealEd::CreateShowSubmenu(
		FNewToolMenuDelegate::CreateLambda([](UToolMenu* Submenu)
		{
			FShowFlagMenuCommands::Get().BuildShowFlagsMenu(Submenu);
		})));

	ShowSubmenuEntry.Visibility = TAttribute<bool>::CreateLambda([this] { return bDisplayShowFlags; });
}

void SMediaProfileMediaOutputDisplay::AppendToolbarCommandList(FToolMenuContext& Context)
{
	Context.AppendCommandList(ShowFlagsCommandList);
}

void SMediaProfileMediaOutputDisplay::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent)
{
	SMediaProfileMediaItemDisplayBase::OnObjectPropertyChanged(InObject, InPropertyChangedEvent);
	
	if (UMediaFrameworkWorldSettingsAssetUserData* CaptureSettings = Cast<UMediaFrameworkWorldSettingsAssetUserData>(InObject))
	{
		if (CaptureSettings != FMediaProfileEditor::FindOrAddMediaFrameworkCaptureSettings())
		{
			return;
		}
		
		if (InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMediaFrameworkCaptureRenderTargetCameraOutputInfo, RenderTarget))
		{
			if (RenderTargetOutputInfoIndex == INDEX_NONE || !CaptureSettings->RenderTargetCaptures.IsValidIndex(RenderTargetOutputInfoIndex))
			{
				return;
			}
	
			TSharedPtr<SMediaCaptureRenderTargetImage> RenderTargetImageWidget = StaticCastSharedPtr<SMediaCaptureRenderTargetImage>(ImageWidget);
			if (!RenderTargetImageWidget.IsValid())
			{
				return;
			}

			RenderTargetImageWidget->Refresh(CaptureSettings->RenderTargetCaptures[RenderTargetOutputInfoIndex].RenderTarget);
			return;
		}

		if (InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMediaFrameworkCaptureCameraViewportCameraOutputInfo, LockedActors))
		{
			if (ViewportOutputInfoIndex == INDEX_NONE || !CaptureSettings->ViewportCaptures.IsValidIndex(ViewportOutputInfoIndex))
			{
				return;
			}
			
			TSharedPtr<SMediaCaptureViewportImage> ViewportImageWidget = StaticCastSharedPtr<SMediaCaptureViewportImage>(ImageWidget);
			if (!ViewportImageWidget.IsValid())
			{
				return;
			}

			ViewportImageWidget->Refresh(CaptureSettings->ViewportCaptures[ViewportOutputInfoIndex].LockedActors);
			return;
		}
	}
}

bool SMediaProfileMediaOutputDisplay::IsCapturingMediaOutput() const
{
	TSharedPtr<FMediaProfileEditor> PinnedMediaProfileEditor = MediaProfileEditor.Pin();
	if (!PinnedMediaProfileEditor.IsValid())
	{
		return false;
	}

	return PinnedMediaProfileEditor->IsMediaOutputCapturing(GetMediaItem());
}

void SMediaProfileMediaOutputDisplay::OnCaptureMethodChanged(UMediaOutput* MediaOutput)
{
	if (MediaOutput != GetMediaItem())
	{
		return;
	}

	ConfigureMediaImage();
}

void SMediaProfileDummyDisplay::Construct(const FArguments& InArgs, const TSharedPtr<SMediaProfileViewport>& InOwningViewport)
{
	SMediaProfileMediaItemDisplayBase::FArguments BaseArgs;
	BaseArgs.MediaProfileEditor(InArgs._MediaProfileEditor);
	BaseArgs.PanelIndex(InArgs._PanelIndex);
	BaseArgs.MediaItemIndex(INDEX_NONE);
	SMediaProfileMediaItemDisplayBase::Construct(BaseArgs, InOwningViewport);
}

void SMediaProfileDummyDisplay::ConfigureMediaImage()
{
	MediaImageContainer->SetContent(
		SNew(SBorder)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.BorderImage(FAppStyle::GetBrush("NoBorder"))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoMediaItemSelectedLabel", "No Media Item selected"))
		]
	);
}

FText SMediaProfileDummyDisplay::GetActiveMediaItemLabel() const
{
	return LOCTEXT("NoMediaItemSelectedLabel", "No Media Item selected");
}

void SMediaProfileDummyDisplay::ChangeActiveMediaItem(UClass* InMediaItemClass, int32 InMediaItemIndex)
{
	constexpr bool bRefreshDisplay = true;
	ChangePanelContents(InMediaItemClass, InMediaItemIndex, bRefreshDisplay);
}

#undef LOCTEXT_NAMESPACE
