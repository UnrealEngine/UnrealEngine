// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMediaSourceOverlay.h"

#include "DetailLayoutBuilder.h"
#include "ImageViewers/MediaSourceImageViewer.h"
#include "IMediaStreamPlayer.h"
#include "MediaPlayer.h"
#include "MediaPlayerEditorModule.h"
#include "MediaStream.h"
#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "Misc/Timespan.h"
#include "Modules/ModuleManager.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/StyleColors.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMediaSourceOverlay"

namespace UE::MediaViewer::Private
{

void SMediaSourceOverlay::PrivateRegisterAttributes(FSlateAttributeDescriptor::FInitializer&)
{
}

void SMediaSourceOverlay::Construct(const FArguments& InArgs, const TSharedRef<FMediaSourceImageViewer>& InImageViewer)
{
	ImageViewerWeak = InImageViewer;

	TrySetFrameRate();

	ChildSlot
	[
		SNew(SVerticalBox)
		
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Fill)
		.MaxSize(400.f)
		[
			CreateSlider()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Fill)
		.Padding(0.f, 5.f, 0.f, 0.f)
		[
			CreateControls()
		]
	];
}

UMediaStream* SMediaSourceOverlay::GetMediaStream() const
{
	if (TSharedPtr<FMediaSourceImageViewer> ImageViewer = ImageViewerWeak.Pin())
	{
		return ImageViewer->GetMediaStream();
	}

	return nullptr;
}

IMediaStreamPlayer* SMediaSourceOverlay::GetMediaStreamPlayer() const
{
	if (UMediaStream* MediaStream = GetMediaStream())
	{
		return MediaStream->GetPlayer().GetInterface();
	}

	return nullptr;
}

UMediaPlayer* SMediaSourceOverlay::GetMediaPlayer() const
{
	if (IMediaStreamPlayer* MediaStreamPlayer = GetMediaStreamPlayer())
	{
		return MediaStreamPlayer->GetPlayer();
	}

	return nullptr;
}

void SMediaSourceOverlay::TrySetFrameRate()
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		// INDEX_NONE here access the currently playing TrackIndex and FormatIndex.
		const float FrameRate = MediaPlayer->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);

		if (!FMath::IsNearlyZero(FrameRate))
		{
			FrameRateFloat = FrameRate;
		}
	}
}

TSharedRef<SWidget> SMediaSourceOverlay::CreateSlider()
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

	TArray<TWeakObjectPtr<UMediaPlayer>> MediaPlayerList;
	MediaPlayerList.Add(MediaPlayer);

	const TSharedRef<IMediaPlayerSlider> MediaPlayerSlider = MediaPlayerEditorModule->CreateMediaPlayerSliderWidget(MediaPlayerList);

	MediaPlayerSlider->SetSliderHandleColor(FSlateColor(EStyleColor::AccentBlue));
	MediaPlayerSlider->SetVisibleWhenInactive(EVisibility::Visible);

	return SNew(SOverlay)
		+ SOverlay::Slot()
		.Padding(5.f, 11.f, 5.f, 11.f)
		[
			SNew(SColorBlock)
			.Color(FStyleColors::Header.GetSpecifiedColor())
			.Size(FVector2D(10.f, 2.f))
		]
		+ SOverlay::Slot()
		[
			MediaPlayerSlider
		];
}

TSharedRef<SWidget> SMediaSourceOverlay::CreateControls()
{
	return SNew(SHorizontalBox)

		// Current frame
		+SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 5.f, 0.f)
		.FillWidth(1.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
			.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
			.ShadowOffset(FVector2D(1.f, 1.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(this, &SMediaSourceOverlay::GetCurrentFrame)
		]

		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		.Padding(0.f, 0.f, 5.f, 0.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
			.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
			.ShadowOffset(FVector2D(1.f, 1.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(INVTEXT("/"))
		]

		// Total fames
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		.Padding(0.f, 0.f, 10.f, 0.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
			.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
			.ShadowOffset(FVector2D(1.f, 1.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(this, &SMediaSourceOverlay::GetTotalFrames)
		]

		// Rewind button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled(this, &SMediaSourceOverlay::Rewind_IsEnabled)
			.OnClicked(this, &SMediaSourceOverlay::Rewind_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FSlateIconFinder::FindIcon("MediaPlateEditor.RewindMedia.Small").GetIcon())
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
			.IsEnabled(this, &SMediaSourceOverlay::Reverse_IsEnabled)
			.OnClicked(this, &SMediaSourceOverlay::Reverse_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FSlateIconFinder::FindIcon("MediaPlateEditor.ReverseMedia.Small").GetIcon())
				.ToolTipText(LOCTEXT("Reverse", "Play media in reverse."))
			]
		]

		// Play button.
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.IsEnabled(this, &SMediaSourceOverlay::Play_IsEnabled)
			.Visibility(this, &SMediaSourceOverlay::Play_GetVisibility)
			.OnClicked(this, &SMediaSourceOverlay::Play_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FSlateIconFinder::FindIcon("MediaPlateEditor.PlayMedia.Small").GetIcon())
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
			.IsEnabled(this, &SMediaSourceOverlay::Pause_IsEnabled)
			.Visibility(this, &SMediaSourceOverlay::Pause_GetVisibility)
			.OnClicked(this, &SMediaSourceOverlay::Pause_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FSlateIconFinder::FindIcon("MediaPlateEditor.PauseMedia.Small").GetIcon())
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
			.IsEnabled(this, &SMediaSourceOverlay::Forward_IsEnabled)
			.OnClicked(this, &SMediaSourceOverlay::Forward_OnClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FSlateIconFinder::FindIcon("MediaPlateEditor.RewindMedia.Small").GetIcon())
				// There is no correct icon pointing forward, so this rotates the rewind icon 180 degrees and adds the required offset.
				.RenderTransform(FSlateRenderTransform(TTransform2<float>(TQuat2<float>(PI), FVector2f(20.f, 20.f))))
				.ToolTipText(LOCTEXT("Forward", "Fast forward the media to the end."))
			]
		]

		// Current time
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		.Padding(10.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
			.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
			.ShadowOffset(FVector2D(1.f, 1.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(this, &SMediaSourceOverlay::GetCurrentTime)
		]

		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		.Padding(5.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
			.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
			.ShadowOffset(FVector2D(1.f, 1.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(INVTEXT("/"))
		]

		// Total time
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(5.f, 0.f, 0.f, 0.f)
		.FillWidth(1.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
			.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
			.ShadowOffset(FVector2D(1.f, 1.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(this, &SMediaSourceOverlay::GetTotalTime)
		];
}

FText SMediaSourceOverlay::GetCurrentFrame() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		if (!FrameRateFloat.IsSet())
		{
			const_cast<SMediaSourceOverlay*>(this)->TrySetFrameRate();
		}

		if (FrameRateFloat.IsSet())
		{
			return FText::AsNumber(FMath::FloorToInt(MediaPlayer->GetTime().GetTotalSeconds() * static_cast<double>(FrameRateFloat.GetValue())) + 1);
		}
	}

	return INVTEXT("-");
}

FText SMediaSourceOverlay::GetTotalFrames() const
{
	if (!TotalFrames.IsSet())
	{
		if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
		{
			if (!FrameRateFloat.IsSet())
			{
				const_cast<SMediaSourceOverlay*>(this)->TrySetFrameRate();
			}

			if (FrameRateFloat.IsSet())
			{
				const FTimespan Duration = MediaPlayer->GetDuration();

				TotalFrames = FText::AsNumber(FMath::FloorToInt(Duration.GetTotalSeconds() * static_cast<double>(FrameRateFloat.GetValue())));
			}
		}
	}

	return TotalFrames.Get(INVTEXT("-"));
}

FText SMediaSourceOverlay::GetCurrentTime() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		if (!FrameRateFloat.IsSet())
		{
			const_cast<SMediaSourceOverlay*>(this)->TrySetFrameRate();
		}

		if (FrameRateFloat.IsSet())
		{
			// No straight conversion from float to FFrameRate, so estimate like this.
			FFrameRate FrameRate(FMath::RoundToInt(1000000.f * FrameRateFloat.GetValue()), 1000000);
			FTimecode Timecode(MediaPlayer->GetTime().GetTotalSeconds(), FrameRate, /* DropFrame */ false, /* Rollover */ false);

			return FText::FromString(Timecode.ToString());
		}
	}

	return INVTEXT("-");
}

FText SMediaSourceOverlay::GetTotalTime() const
{
	if (!TotalTime.IsSet())
	{
		if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
		{
			if (!FrameRateFloat.IsSet())
			{
				const_cast<SMediaSourceOverlay*>(this)->TrySetFrameRate();
			}

			if (FrameRateFloat.IsSet())
			{
				// No straight conversion from float to FFrameRate, so estimate like this.
				const FFrameRate FrameRate(FMath::RoundToInt(1000000.f * FrameRateFloat.GetValue()), 1000000);
				const FTimecode Timecode(MediaPlayer->GetDuration().GetTotalSeconds(), FrameRate, /* DropFrame */ false, /* Rollover */ false);

				TotalTime = FText::FromString(Timecode.ToString());
			}
		}
	}

	return TotalTime.Get(INVTEXT("-"));
}

bool SMediaSourceOverlay::Rewind_IsEnabled() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		return MediaPlayer->IsReady() &&
			MediaPlayer->SupportsSeeking() &&
			MediaPlayer->GetTime() > FTimespan::Zero();
	}

	return false;
}

FReply SMediaSourceOverlay::Rewind_OnClicked()
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		MediaPlayer->Pause();
		MediaPlayer->Rewind();
	}

	return FReply::Handled();
}

bool SMediaSourceOverlay::Reverse_IsEnabled() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		const float Rate = FMath::Abs(MediaPlayer->GetRate());

		return MediaPlayer->IsReady() && MediaPlayer->SupportsRate(Rate > 0 ? -Rate : -1.f, /* Unthinned */ true);
	}

	return false;
}

FReply SMediaSourceOverlay::Reverse_OnClicked()
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		const float Rate = FMath::Abs(MediaPlayer->GetRate());

		MediaPlayer->SetRate(Rate > 0 ? -Rate : -1.f);
	}

	return FReply::Handled();
}

bool SMediaSourceOverlay::Play_IsEnabled() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		return MediaPlayer->IsReady()
			&& (!MediaPlayer->IsPlaying() || (MediaPlayer->GetRate() != 1.0f));
	}

	return false;
}

EVisibility SMediaSourceOverlay::Play_GetVisibility() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		return MediaPlayer->IsPlaying() 
			? EVisibility::Collapsed 
			: EVisibility::Visible;
	}

	return EVisibility::Visible;
}

FReply SMediaSourceOverlay::Play_OnClicked()
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		MediaPlayer->Play();
	}

	return FReply::Handled();
}

bool SMediaSourceOverlay::Pause_IsEnabled() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		return MediaPlayer->CanPause() && !MediaPlayer->IsPaused();
	}

	return false;
}

EVisibility SMediaSourceOverlay::Pause_GetVisibility() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		const bool bIsVisible = MediaPlayer->CanPause() && !MediaPlayer->IsPaused();
		
		return bIsVisible 
			? EVisibility::Visible 
			: EVisibility::Collapsed;
	}

	return EVisibility::Visible;
}

FReply SMediaSourceOverlay::Pause_OnClicked()
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		MediaPlayer->Pause();
	}

	return FReply::Handled();
}

bool SMediaSourceOverlay::Forward_IsEnabled() const
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		return MediaPlayer->IsReady();
	}

	return false;
}

FReply SMediaSourceOverlay::Forward_OnClicked()
{
	if (UMediaPlayer* MediaPlayer = GetMediaPlayer())
	{
		// INDEX_NONE here access the currently playing TrackIndex and FormatIndex.
		const double FrameRate = MediaPlayer->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);

		if (!FMath::IsNearlyZero(FrameRate))
		{
			MediaPlayer->Pause();

			const double FrameTime = 1.0 / FrameRate;
			FTimespan SeekLocation = MediaPlayer->GetDuration();
			SeekLocation -= FTimespan::FromSeconds(FrameTime);

			MediaPlayer->Seek(SeekLocation);
		}
	}

	return FReply::Handled();
}

}

#undef LOCTEXT_NAMESPACE
