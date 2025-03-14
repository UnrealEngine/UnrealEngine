// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "LiveLinkHubPlaybackController.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

class FLiveLinkHub;

#define LOCTEXT_NAMESPACE "LiveLinkHub.PlaybackControl"


DECLARE_DELEGATE_RetVal(FQualifiedFrameTime, FOnGetPlaybackTime);

enum class ELiveLinkHubPlaybackState : uint8
{
	NotInPlayback,
	Playing,
	Paused
};

DECLARE_DELEGATE_RetVal(ELiveLinkHubPlaybackState, FOnGetPlaybackState);

/**
 * Lightweight playback control widget.
 */
class SLiveLinkHubPlaybackControl : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal(bool, FSimplePredicate);

	SLATE_BEGIN_ARGS(SLiveLinkHubPlaybackControl) {}
		SLATE_EVENT(FOnGetPlaybackState, OnGetPlaybackState)
		SLATE_EVENT(FSimpleDelegate, OnResumePlayback)
		SLATE_EVENT(FSimpleDelegate, OnPausePlayback)
		SLATE_EVENT(FSimpleDelegate, OnExitPlayback)
		SLATE_EVENT(FOnGetPlaybackTime, OnGetPlaybackTime)
	SLATE_END_ARGS()

	/**
		* @param InArgs
		* @param InStatusBarId Unique ID needed for the status bar
		*/
	void Construct(const FArguments& InArgs)
	{
		OnResumePlaybackDelegate = InArgs._OnResumePlayback;
		OnPausePlaybackDelegate = InArgs._OnPausePlayback;
		OnExitPlaybackDelegate = InArgs._OnExitPlayback;
		OnGetPlaybackTimeDelegate = InArgs._OnGetPlaybackTime;
		OnGetPlaybackStateDelegate = InArgs._OnGetPlaybackState;

		ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.Padding(2.0f)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Visibility(this, &SLiveLinkHubPlaybackControl::GetPlaybackControlsVisibility)
				.Text(this, &SLiveLinkHubPlaybackControl::GetPlaybackTime)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.OnClicked(this, &SLiveLinkHubPlaybackControl::OnClickPlaybackButton)
				.Visibility(this, &SLiveLinkHubPlaybackControl::GetPlaybackControlsVisibility)
				.ToolTipText_Lambda([this]()
				{
					return IsPaused() ? LOCTEXT("PlayButton", "Play") : LOCTEXT("PauseButton", "Pause");
				})
				.ButtonStyle(FAppStyle::Get(), "Animation.PlayControlsButton")
				.ContentPadding(0.0f)
				[
					SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Image(this, &SLiveLinkHubPlaybackControl::GetPlayIcon)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "Animation.PlayControlsButton")
				.ContentPadding(0.0f)
				.Visibility(this, &SLiveLinkHubPlaybackControl::GetPlaybackControlsVisibility)
				.OnClicked(this, &SLiveLinkHubPlaybackControl::OnClickExitPlaybackButton)
				.ToolTipText(LOCTEXT("EjectButtonToolTip", "Exit Playback"))
				[
					SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("LevelViewport.EjectActorPilot.Small"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		];
	}

	/** Get a formatted text version of the current playback time. */
	FText GetPlaybackTime() const
	{
		FText FormattedText = INVTEXT("0:00");
		if (OnGetPlaybackTimeDelegate.IsBound())
		{
			const FQualifiedFrameTime Time = OnGetPlaybackTimeDelegate.Execute();
			const FTimecode Timecode = Time.ToTimecode();

			TStringBuilder<64> Builder;

			if (Timecode.Hours != 0)
			{
				Builder.Appendf(TEXT("%02d:%02d:%02d;%02d"), FMath::Abs(Timecode.Hours), FMath::Abs(Timecode.Minutes), FMath::Abs(Timecode.Seconds), FMath::Abs(Timecode.Frames));
			}
			else
			{
				Builder.Appendf(TEXT("%02d:%02d;%02d"), FMath::Abs(Timecode.Minutes), FMath::Abs(Timecode.Seconds), FMath::Abs(Timecode.Frames));
			}

			FormattedText = FText::FromString(Builder.ToString());
		}

		return FormattedText;
	}

	/** Handles user clicking either the play/pause button. */
	FReply OnClickPlaybackButton()
	{
		if (IsPaused())
		{
			OnResumePlaybackDelegate.ExecuteIfBound();
		}
		else
		{
			OnPausePlaybackDelegate.ExecuteIfBound();
		}
		return FReply::Handled();
	}

	/** Handles the user clicking the eject button to exit playback. */
	FReply OnClickExitPlaybackButton()
	{
		OnExitPlaybackDelegate.ExecuteIfBound();
		return FReply::Handled();
	}

	/** Returns whether the current recording playing back is paused. */
	bool IsPaused() const
	{
		return OnGetPlaybackStateDelegate.Execute() == ELiveLinkHubPlaybackState::Paused;
	}

	/** Get the icon for the play/pause button. */
	const FSlateBrush* GetPlayIcon() const
	{
		return IsPaused() ? FAppStyle::Get().GetBrush("Animation.Forward") : FAppStyle::Get().GetBrush("Animation.Pause");
	}

	/** Get the visibility of the controls (Only visible when a recording is playing back.) */
	EVisibility GetPlaybackControlsVisibility() const
	{
		return OnGetPlaybackStateDelegate.Execute() != ELiveLinkHubPlaybackState::NotInPlayback ? EVisibility::Visible : EVisibility::Collapsed;
	}

private:
	//~ Playback Delegates 
	FOnGetPlaybackState OnGetPlaybackStateDelegate;
	FSimpleDelegate OnResumePlaybackDelegate;
	FSimpleDelegate OnPausePlaybackDelegate;
	FSimpleDelegate OnExitPlaybackDelegate;
	FOnGetPlaybackTime OnGetPlaybackTimeDelegate;
};

#undef LOCTEXT_NAMESPACE /* LiveLinkHub.PlaybackControl */
