// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "IMediaStreamPlayer.h"
#include "MediaPlayerEditorModule.h"
#include "MediaStream.h"
#include "MediaStreamEditorSequencerLibrary.h"
#include "MediaStreamEditorStyle.h"
#include "MediaStreamEnums.h"
#include "MediaStreamPlayerConfig.h"
#include "Modules/ModuleManager.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MediaStreamCustomization"

class SMediaStreamRefreshSliderWidget : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SMediaStreamRefreshSliderWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMediaStream* InMediaStream)
	{
		MediaStreamWeak = InMediaStream;

		SetCanTick(true);

		ChildSlot
		[
			SAssignNew(Content, SBox)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				CreateSlider()
			]
		];
	}

	virtual void Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
	{
		SCompoundWidget::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);

		UMediaPlayer* MediaPlayer = GetMediaPlayer();
		UMediaPlayer* CurrentMediaPlayer = MediaPlayerWeak.Get();

		if (MediaPlayer != CurrentMediaPlayer)
		{
			Content->SetContent(CreateSlider());
		}
	}

private:
	TWeakObjectPtr<UMediaStream> MediaStreamWeak;
	TWeakObjectPtr<UMediaPlayer> MediaPlayerWeak;
	TSharedPtr<SBox> Content;

	UMediaPlayer* GetMediaPlayer() const
	{
		UMediaStream* MediaStream = MediaStreamWeak.Get();

		if (!MediaStream)
		{
			return nullptr;
		}

		IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface();

		if (!MediaStreamPlayer)
		{
			return nullptr;
		}

		return MediaStreamPlayer->GetPlayer();
	}

	TSharedRef<SWidget> CreateSlider()
	{
		UMediaPlayer* MediaPlayer = GetMediaPlayer();

		if (!MediaPlayer)
		{
			return SNullWidget::NullWidget;
		}

		IMediaPlayerEditorModule* MediaPlayerEditorModule = FModuleManager::LoadModulePtr<IMediaPlayerEditorModule>("MediaPlayerEditor");

		if (!MediaPlayerEditorModule)
		{
			return SNullWidget::NullWidget;
		}

		MediaPlayerWeak = MediaPlayer;

		TArray<TWeakObjectPtr<UMediaPlayer>> MediaPlayerList;
		MediaPlayerList.Add(MediaPlayer);

		const TSharedRef<IMediaPlayerSlider> MediaPlayerSlider = MediaPlayerEditorModule->CreateMediaPlayerSliderWidget(MediaPlayerList);

		MediaPlayerSlider->SetSliderHandleColor(FSlateColor(EStyleColor::AccentBlue));
		MediaPlayerSlider->SetVisibleWhenInactive(EVisibility::Visible);

		return MediaPlayerSlider;
	}
};

FMediaStreamCustomization::FMediaStreamCustomization()
{
}

void FMediaStreamCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	// Get objects we are editing.
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);
	MediaStreamsList.Reserve(Objects.Num());

	for (TWeakObjectPtr<UObject>& Obj : Objects)
	{
		TWeakObjectPtr<UMediaStream> MediaStream = Cast<UMediaStream>(Obj.Get());
		if (MediaStream.IsValid())
		{
			MediaStreamsList.Add(MediaStream);
		}
	}

	if (MediaStreamsList.IsEmpty())
	{
		return;
	}

	IDetailCategoryBuilder& MediaStreamCategory = InDetailBuilder.EditCategory("Media Stream");

	AddControlControls(MediaStreamCategory);
}

void FMediaStreamCustomization::AddControlControls(IDetailCategoryBuilder& InMediaStreamCategory)
{
	IDetailGroup& ControlGroup = InMediaStreamCategory.AddGroup(TEXT("Control"), LOCTEXT("Control", "Control"));

	TWeakPtr<FMediaStreamCustomization> WeakSelf = StaticCastWeakPtr<FMediaStreamCustomization>(AsWeak());
	const ISlateStyle* Stream = &FMediaStreamEditorStyle::Get().Get();

	// Add media player playback slider
	ControlGroup.AddWidgetRow()
		.IsEnabled(TAttribute<bool>::CreateSPLambda(this, 
			[this]()
			{
				if (UMediaStream* MediaStream = GetMediaStream())
				{
					return !FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream);
				}

				return false;
			}))
		[
			SNew(SMediaStreamRefreshSliderWidget, GetMediaStream())
		];

	// Add media control buttons.
	ControlGroup.AddWidgetRow()
	[
		SNew(SHorizontalBox)

		// Open button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.Visibility_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (MediaStream->HasValidSource())
							{
								if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
								{
									if (UMediaPlayer* MediaPlayer = MediaStreamPlayer->GetPlayer())
									{
										if (MediaPlayer->IsClosed())
										{
											return EVisibility::Visible;
										}

										return EVisibility::Collapsed;
									}
								}

								return EVisibility::Visible;
							}
						}
					}

					return EVisibility::Collapsed;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
							{
								MediaStreamPlayer->OpenSource();
							}
						}

						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.OpenMedia.Small"))
				.ToolTipText(LOCTEXT("Open Media", "Opens the current media, if the source is valid."))
			]
		]

		// Close button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.Visibility_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (MediaStream->HasValidSource())
							{
								if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
								{
									if (UMediaPlayer* MediaPlayer = MediaStreamPlayer->GetPlayer())
									{
										if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
										{
											if (!MediaPlayer->IsClosed())
											{
												return EVisibility::Visible;
											}
										}
									}
								}
							}
						}
					}

					return EVisibility::Collapsed;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
							{
								MediaStreamPlayer->Close();
							}
						}

						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.CloseMedia.Small"))
				.ToolTipText(LOCTEXT("Close Media", "Closes the currently opened media."))
			]
		]

		// Rewind button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
							{
								if (const UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
								{
									return MediaPlayer->IsReady() &&
										MediaPlayer->SupportsSeeking() &&
										MediaPlayer->GetTime() > FTimespan::Zero();
								}
							}
						}
					}

					return false;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						Self->OnPlaybackSeek(EMediaStreamPlaybackSeek::Previous);
						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.RewindMedia.Small"))
				.ToolTipText(LOCTEXT("Rewind", "Rewind the media to the beginning"))
			]
		]

		// Reverse button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
							{
								if (UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
								{
									const float Rate = FMath::Abs(MediaPlayer->GetRate());

									return MediaPlayer->IsReady() && Self->IsRateSupported(Rate > 0 ? -Rate : -1.f);
								}
							}
						}
					}

					return false;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						Self->OnChangePlaybackDirection(EMediaStreamPlaybackDirection::Backward);
						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.ReverseMedia.Small"))
				.ToolTipText(LOCTEXT("Reverse", "Reverse media playback"))
			]
		]

		// Play button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
							{
								// Is the player paused or fast forwarding/rewinding?
								if (const UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
								{
									return MediaPlayer->IsReady()
										&& (!MediaPlayer->IsPlaying() || (MediaPlayer->GetRate() != 1.0f));
								}
							}
						}
					}

					return false;
				})
			.Visibility_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (const UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
						{
							return MediaPlayer->IsPlaying() ? EVisibility::Collapsed : EVisibility::Visible;
						}
					}

					return EVisibility::Visible;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						Self->OnChangePlaybackState(EMediaStreamPlaybackState::Play);
						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.PlayMedia.Small"))
				.ToolTipText(LOCTEXT("Play", "Start media playback"))
			]
		]

		// Pause button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
							{
								if (const UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
								{
									return MediaPlayer->CanPause() && !MediaPlayer->IsPaused();
								}
							}
						}
					}

					return false;
				})
			.Visibility_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (const UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
						{
							const bool bIsVisible = MediaPlayer->CanPause() && !MediaPlayer->IsPaused();
							return bIsVisible ? EVisibility::Visible : EVisibility::Collapsed;
						}
					}

					return EVisibility::Collapsed;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						Self->OnChangePlaybackState(EMediaStreamPlaybackState::Pause);
						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.PauseMedia.Small"))
				.ToolTipText(LOCTEXT("Pause", "Pause media playback"))
			]
		]

		// Forward button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
							{
								if (UMediaPlayer* MediaPlayer = Self->GetMediaPlayer())
								{
									return MediaPlayer->IsReady();
								}
							}
						}
					}

					return false;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						Self->OnPlaybackSeek(EMediaStreamPlaybackSeek::End);
						return FReply::Handled();
					}

					return FReply::Unhandled();
				})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(Stream->GetBrush("MediaStreamEditor.ForwardMedia.Small"))
				.RenderTransform(FSlateRenderTransform(TTransform2<float>(TQuat2<float>(PI), FVector2f(20.f, 20.f))))
				.ToolTipText(LOCTEXT("Forward", "Fast forward media playback"))
			]
		]

		// Add Media Track
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled_Lambda([WeakSelf]
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (UMediaStream* MediaStream = Self->GetMediaStream())
						{
							return FMediaStreamEditorSequencerLibrary::CanAddTrack(MediaStream);
						}
					}

					return false;
				})
			.OnClicked_Lambda([WeakSelf]() -> FReply
				{
					if (const TSharedPtr<FMediaStreamCustomization> Self = WeakSelf.Pin())
					{
						if (Self->MediaStreamsList.Num() == 1)
						{
							if (UMediaStream* MediaStream = Self->MediaStreamsList[0].Get())
							{
								FMediaStreamEditorSequencerLibrary::AddTrack(MediaStream);
							}
						}
					}

					return FReply::Unhandled();
				})
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("AddTrack", "Add Track"))
			]
		]
	];
}

void FMediaStreamCustomization::OnChangePlaybackState(EMediaStreamPlaybackState InState)
{
	for (TWeakObjectPtr<UMediaStream>& MediaStreamPtr : MediaStreamsList)
	{
		if (UMediaStream* MediaStream = MediaStreamPtr.Get())
		{
			if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
			{
				if (MediaStreamPlayer->IsReadOnly())
				{
					continue;
				}

				switch (InState)
				{
					case EMediaStreamPlaybackState::Play:
					{
						const float RequestedRate = FMath::Abs(MediaStreamPlayer->GetPlayerConfig().Rate);

						if (RequestedRate != MediaStreamPlayer->GetPlayerConfig().Rate)
						{
							FMediaStreamPlayerConfig PlayerConfig = MediaStreamPlayer->GetPlayerConfig();
							PlayerConfig.Rate = RequestedRate;

							MediaStreamPlayer->SetPlayerConfig(PlayerConfig);
						}

						MediaStreamPlayer->Play();
						break;
					}

					case EMediaStreamPlaybackState::Pause:
						MediaStreamPlayer->Pause();
						break;
				}
			}
		}
	}
}

void FMediaStreamCustomization::OnChangePlaybackDirection(EMediaStreamPlaybackDirection InDirection)
{
	for (TWeakObjectPtr<UMediaStream>& MediaStreamPtr : MediaStreamsList)
	{
		if (UMediaStream* MediaStream = MediaStreamPtr.Get())
		{
			if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
			{
				if (MediaStreamPlayer->IsReadOnly())
				{
					continue;
				}

				const float RequestedRate = FMath::Abs(MediaStreamPlayer->GetPlayerConfig().Rate)
					* (InDirection == EMediaStreamPlaybackDirection::Forward ? 1.f : -1.f);

				if (RequestedRate != MediaStreamPlayer->GetPlayerConfig().Rate)
				{
					FMediaStreamPlayerConfig PlayerConfig = MediaStreamPlayer->GetPlayerConfig();
					PlayerConfig.Rate = RequestedRate;

					MediaStreamPlayer->SetPlayerConfig(PlayerConfig);
				}
			}
		}
	}
}

void FMediaStreamCustomization::OnPlaybackSeek(EMediaStreamPlaybackSeek InPosition)
{
	for (TWeakObjectPtr<UMediaStream>& MediaStreamPtr : MediaStreamsList)
	{
		if (UMediaStream* MediaStream = MediaStreamPtr.Get())
		{
			if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
			{
				if (MediaStreamPlayer->IsReadOnly())
				{
					continue;
				}

				switch (InPosition)
				{
					case EMediaStreamPlaybackSeek::Previous:
						MediaStreamPlayer->Previous();
						break;

					case EMediaStreamPlaybackSeek::Start:
						MediaStreamPlayer->Rewind();
						break;

					case EMediaStreamPlaybackSeek::End:
						MediaStreamPlayer->FastForward();
						break;

					case EMediaStreamPlaybackSeek::Next:
						MediaStreamPlayer->Next();
						break;
				}
			}
		}
	}
}

UMediaStream* FMediaStreamCustomization::GetMediaStream() const
{
	for (const TWeakObjectPtr<UMediaStream>& MediaStreamPtr : MediaStreamsList)
	{
		if (UMediaStream* MediaStream = MediaStreamPtr.Get())
		{
			return MediaStream;
		}
	}

	return nullptr;
}

UMediaPlayer* FMediaStreamCustomization::GetMediaPlayer() const
{
	for (const TWeakObjectPtr<UMediaStream>& MediaStreamPtr : MediaStreamsList)
	{
		if (UMediaStream* MediaStream = MediaStreamPtr.Get())
		{
			if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
			{				
				if (UMediaPlayer* MediaPlayer = MediaStreamPlayer->GetPlayer())
				{
					return MediaPlayer;
				}
			}
		}
	}

	return nullptr;
}

TArray<TWeakObjectPtr<UMediaPlayer>> FMediaStreamCustomization::GetMediaPlayers() const
{
	TArray<TWeakObjectPtr<UMediaPlayer>> MediaPlayers;
	MediaPlayers.Reserve(MediaStreamsList.Num());

	for (const TWeakObjectPtr<UMediaStream>& MediaStreamPtr : MediaStreamsList)
	{
		if (UMediaStream* MediaStream = MediaStreamPtr.Get())
		{
			if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
			{
				if (UMediaPlayer* MediaPlayer = MediaStreamPlayer->GetPlayer())
				{
					MediaPlayers.Add(MediaPlayer);
				}
			}
		}
	}

	return MediaPlayers;
}

bool FMediaStreamCustomization::IsRateSupported(float InRate) const
{
	UMediaPlayer* MediaPlayer = GetMediaPlayer();

	if (!MediaPlayer)
	{
		return false;
	}

	return MediaPlayer->SupportsRate(InRate, /* Unthinned */ true);
}

#undef LOCTEXT_NAMESPACE
