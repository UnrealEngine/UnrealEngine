// Copyright Epic Games, Inc. All Rights Reserved.

#include "DetailsPanel/SMediaStreamPlaybackControls.h"

#include "DetailLayoutBuilder.h"
#include "IMediaStreamPlayer.h"
#include "MediaPlayer.h"
#include "MediaStream.h"
#include "MediaStreamEditorSequencerLibrary.h"
#include "MediaStreamEditorStyle.h"
#include "MediaStreamEnums.h"
#include "MediaStreamPlayerConfig.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMediaStreamPlaybackControls"

namespace UE::MediaStreamEditor
{

void SMediaStreamPlaybackControls::Construct(const FArguments& InArgs, UMediaStream* InMediaStream)
{
	MediaStreamWeak = InMediaStream;

	const ISlateStyle* MediaStreamStyle = &FMediaStreamEditorStyle::Get().Get();

	ChildSlot
	[
		SNew(SHorizontalBox)

		// Open button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.Visibility(this, &SMediaStreamPlaybackControls::Open_GetVisibility)
			.OnClicked(this, &SMediaStreamPlaybackControls::Open_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.OpenMedia.Small"))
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
			.Visibility(this, &SMediaStreamPlaybackControls::Close_GetVisibility)
			.OnClicked(this, &SMediaStreamPlaybackControls::Close_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.CloseMedia.Small"))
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
			.IsEnabled(this, &SMediaStreamPlaybackControls::Rewind_IsEnabled)
			.OnClicked(this, &SMediaStreamPlaybackControls::Rewind_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.RewindMedia.Small"))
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
			.IsEnabled(this, &SMediaStreamPlaybackControls::Reverse_IsEnabled)
			.OnClicked(this, &SMediaStreamPlaybackControls::Reverse_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.ReverseMedia.Small"))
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
			.Visibility(this, &SMediaStreamPlaybackControls::Play_GetVisibility)
			.IsEnabled(this, &SMediaStreamPlaybackControls::Play_IsEnabled)
			.OnClicked(this, &SMediaStreamPlaybackControls::Play_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.PlayMedia.Small"))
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
			.Visibility(this, &SMediaStreamPlaybackControls::Pause_GetVisibility)
			.IsEnabled(this, &SMediaStreamPlaybackControls::Pause_IsEnabled)
			.OnClicked(this, &SMediaStreamPlaybackControls::Pause_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.PauseMedia.Small"))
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
			.IsEnabled(this, &SMediaStreamPlaybackControls::Forward_IsEnabled)
			.OnClicked(this, &SMediaStreamPlaybackControls::Forward_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(MediaStreamStyle->GetBrush("MediaStreamEditor.ForwardMedia.Small"))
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
			.ContentPadding(FMargin(0.f, 4.f, 0.f, 3.f))
			.VAlign(VAlign_Center)
			.Visibility(this, &SMediaStreamPlaybackControls::AddTrack_GetVisibility)
			.OnClicked(this, &SMediaStreamPlaybackControls::AddTrack_OnClicked)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("AddTrack", "Add Track"))
			]
		]
	];
}

UMediaStream* SMediaStreamPlaybackControls::GetMediaStream() const
{
	return MediaStreamWeak.Get();
}

UMediaPlayer* SMediaStreamPlaybackControls::GetMediaPlayer() const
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

void SMediaStreamPlaybackControls::OnChangePlaybackState(EMediaStreamPlaybackState InState)
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
		{
			if (MediaStreamPlayer->IsReadOnly())
			{
				return;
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

void SMediaStreamPlaybackControls::OnChangePlaybackDirection(EMediaStreamPlaybackDirection InDirection)
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
		{
			if (MediaStreamPlayer->IsReadOnly())
			{
				return;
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

void SMediaStreamPlaybackControls::OnPlaybackSeek(EMediaStreamPlaybackSeek InPosition)
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
		{
			if (MediaStreamPlayer->IsReadOnly())
			{
				return;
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

bool SMediaStreamPlaybackControls::IsRateSupported(float InRate) const
{
	UMediaPlayer* MediaPlayer = GetMediaPlayer();

	return MediaPlayer && MediaPlayer->SupportsRate(InRate, /* Unthinned */ true);
}

EVisibility SMediaStreamPlaybackControls::Open_GetVisibility() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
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

	return EVisibility::Collapsed;
}

FReply SMediaStreamPlaybackControls::Open_OnClicked()
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
		{
			MediaStreamPlayer->OpenSource();
		}
	}

	return FReply::Handled();
}

EVisibility SMediaStreamPlaybackControls::Close_GetVisibility() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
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

	return EVisibility::Collapsed;
}

FReply SMediaStreamPlaybackControls::Close_OnClicked()
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (IMediaStreamPlayer* MediaStreamPlayer = MediaStream->GetPlayer().GetInterface())
		{
			MediaStreamPlayer->Close();
		}
	}

	return FReply::Handled();
}

bool SMediaStreamPlaybackControls::Rewind_IsEnabled() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
		{
			if (const UMediaPlayer* MediaPlayer = GetMediaPlayer())
			{
				return MediaPlayer->IsReady() &&
					MediaPlayer->SupportsSeeking() &&
					MediaPlayer->GetTime() > FTimespan::Zero();
			}
		}
	}

	return false;
}

FReply SMediaStreamPlaybackControls::Rewind_OnClicked()
{
	OnPlaybackSeek(EMediaStreamPlaybackSeek::Previous);
	return FReply::Handled();
}

bool SMediaStreamPlaybackControls::Reverse_IsEnabled() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
		{
			if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
			{
				const float Rate = FMath::Abs(MediaPlayer->GetRate());

				return MediaPlayer->IsReady() && IsRateSupported(Rate > 0 ? -Rate : -1.f);
			}
		}
	}

	return false;
}

FReply SMediaStreamPlaybackControls::Reverse_OnClicked()
{
	OnChangePlaybackDirection(EMediaStreamPlaybackDirection::Backward);
	return FReply::Handled();
}

EVisibility SMediaStreamPlaybackControls::Play_GetVisibility() const
{
	if (const UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		return MediaPlayer->IsPlaying() ? EVisibility::Collapsed : EVisibility::Visible;
	}

	return EVisibility::Visible;
}

bool SMediaStreamPlaybackControls::Play_IsEnabled() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
		{
			// Is the player paused or fast forwarding/rewinding?
			if (const UMediaPlayer* MediaPlayer = GetMediaPlayer())
			{
				return MediaPlayer->IsReady()
					&& (!MediaPlayer->IsPlaying() || (MediaPlayer->GetRate() != 1.0f));
			}
		}
	}

	return false; 
}

FReply SMediaStreamPlaybackControls::Play_OnClicked()
{
	OnChangePlaybackState(EMediaStreamPlaybackState::Play);
	return FReply::Handled();
}

EVisibility SMediaStreamPlaybackControls::Pause_GetVisibility() const
{
	if (const UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		const bool bIsVisible = MediaPlayer->CanPause() && !MediaPlayer->IsPaused();
		return bIsVisible ? EVisibility::Visible : EVisibility::Collapsed;
	}

	return EVisibility::Collapsed;
}

bool SMediaStreamPlaybackControls::Pause_IsEnabled() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
		{
			if (const UMediaPlayer* MediaPlayer = GetMediaPlayer())
			{
				return MediaPlayer->CanPause() && !MediaPlayer->IsPaused();
			}
		}
	}

	return false;
}

FReply SMediaStreamPlaybackControls::Pause_OnClicked()
{
	OnChangePlaybackState(EMediaStreamPlaybackState::Pause);
	return FReply::Handled();
}

bool SMediaStreamPlaybackControls::Forward_IsEnabled() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (!FMediaStreamEditorSequencerLibrary::HasTrack(MediaStream))
		{
			if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
			{
				return MediaPlayer->IsReady();
			}
		}
	}

	return false;
}

FReply SMediaStreamPlaybackControls::Forward_OnClicked()
{
	OnPlaybackSeek(EMediaStreamPlaybackSeek::End);
	return FReply::Handled();
}

EVisibility SMediaStreamPlaybackControls::AddTrack_GetVisibility() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		if (FMediaStreamEditorSequencerLibrary::CanAddTrack(MediaStream))
		{
			return EVisibility::Visible;
		}
	}

	return EVisibility::Collapsed;
}

FReply SMediaStreamPlaybackControls::AddTrack_OnClicked()
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		FMediaStreamEditorSequencerLibrary::AddTrack(MediaStream);
	}

	return FReply::Unhandled();
}

} // UE::MediaStreamEditor

#undef LOCTEXT_NAMESPACE
