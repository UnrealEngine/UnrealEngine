// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationPreview/SCharacterAnimationPreviewBar.h"

#include "SScrubControlPanel.h"
#include "Styling/AppStyle.h"
#include "Tools/AnimationPreview/CharacterAnimationPreviewTool.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCharacterAnimationPreviewBar"

void SCharacterAnimationPreviewBar::Construct(const FArguments& InArgs)
{
	Tool = InArgs._Tool;

	TArray<FTransportControlWidget> TransportControlWidgets;
	TransportControlWidgets.Add(FTransportControlWidget(ETransportControlWidgetType::BackwardPlay));
	TransportControlWidgets.Add(FTransportControlWidget(ETransportControlWidgetType::ForwardPlay));
	TransportControlWidgets.Add(FTransportControlWidget(FOnMakeTransportWidget::CreateSP(this, &SCharacterAnimationPreviewBar::MakeStopButton)));

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Menu.Background"))
		.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.5f))
		.Padding(FMargin(2.0f, 1.0f))
		[
			SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SNew(SScrubControlPanel)
				.IsEnabled(this, &SCharacterAnimationPreviewBar::IsPreviewAvailable)
				.bDisplayAnimScrubBarEditing(true)
				.Clipping(EWidgetClipping::ClipToBounds)
				.Value(this, &SCharacterAnimationPreviewBar::GetCurrentPlayTime)
				.NumOfKeys(this, &SCharacterAnimationPreviewBar::GetNumberOfKeys)
				.SequenceLength(this, &SCharacterAnimationPreviewBar::GetAnimationLength)
				.DisplayDrag(true)
				.OnValueChanged(this, &SCharacterAnimationPreviewBar::HandleScrubValueChanged)
				.OnBeginSliderMovement(this, &SCharacterAnimationPreviewBar::HandleScrubBegin)
				.OnEndSliderMovement(this, &SCharacterAnimationPreviewBar::HandleScrubEnd)
				.OnClickedForwardPlay(this, &SCharacterAnimationPreviewBar::HandleForwardClicked)
				.OnClickedBackwardPlay(this, &SCharacterAnimationPreviewBar::HandleBackwardClicked)
				.OnGetPlaybackMode(this, &SCharacterAnimationPreviewBar::GetPlaybackMode)
				.ViewInputMin(0.0f)
				.ViewInputMax(this, &SCharacterAnimationPreviewBar::GetAnimationLength)
				.bAllowZoom(false)
				.IsRealtimeStreamingMode(false)
				.TransportControlWidgetsToCreate(TransportControlWidgets)
			]

			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Padding(2.0f)
				.Visibility(this, &SCharacterAnimationPreviewBar::GetUnavailableMessageVisibility)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SelectAnimationMessage", "Select an animation in Preview Scene Details to enable playback"))
				]
			]
		]
	];
}

TSharedRef<SWidget> SCharacterAnimationPreviewBar::MakeStopButton()
{
	// SScrubControlPanel has no built-in stop control, so it is supplied as a custom transport widget.
	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "Animation.PlayControlsButton")
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.IsFocusable(false)
		.ContentPadding(0.0f)
		.OnClicked(this, &SCharacterAnimationPreviewBar::HandleStopClicked)
		.ToolTipText(LOCTEXT("StopTooltip", "Stop"))
		[
			SNew(SImage)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Image(FAppStyle::Get().GetBrush("Animation.Stop"))
		];
}

UCharacterAnimationPreviewTool* SCharacterAnimationPreviewBar::GetTool() const
{
	return Tool.Get().Get();
}

bool SCharacterAnimationPreviewBar::IsPreviewAvailable() const
{
	const UCharacterAnimationPreviewTool* PreviewTool = GetTool();
	return PreviewTool && PreviewTool->IsPreviewAvailable();
}

EVisibility SCharacterAnimationPreviewBar::GetUnavailableMessageVisibility() const
{
	return IsPreviewAvailable() ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
}

EPlaybackMode::Type SCharacterAnimationPreviewBar::GetPlaybackMode() const
{
	const UCharacterAnimationPreviewTool* PreviewTool = GetTool();
	if (!PreviewTool)
	{
		return EPlaybackMode::Stopped;
	}

	switch (PreviewTool->GetAnimationPlayState())
	{
		case ECharacterAnimationPreviewPlayState::PlayingForward:
			return EPlaybackMode::PlayingForward;
		case ECharacterAnimationPreviewPlayState::PlayingReverse:
			return EPlaybackMode::PlayingReverse;
		default:
			return EPlaybackMode::Stopped;
	}
}

float SCharacterAnimationPreviewBar::GetCurrentPlayTime() const
{
	const UCharacterAnimationPreviewTool* PreviewTool = GetTool();
	return PreviewTool ? PreviewTool->GetCurrentPlayTime() : 0.0f;
}

float SCharacterAnimationPreviewBar::GetAnimationLength() const
{
	const UCharacterAnimationPreviewTool* PreviewTool = GetTool();
	return PreviewTool ? PreviewTool->GetAnimationLength() : 0.0f;
}

uint32 SCharacterAnimationPreviewBar::GetNumberOfKeys() const
{
	const UCharacterAnimationPreviewTool* PreviewTool = GetTool();
	return PreviewTool ? static_cast<uint32>(FMath::Max(PreviewTool->GetNumberOfKeys(), 0)) : 0;
}

FReply SCharacterAnimationPreviewBar::HandleForwardClicked()
{
	if (UCharacterAnimationPreviewTool* PreviewTool = GetTool())
	{
		// A second click on the active direction pauses, matching the MetaHuman Character animation bar.
		if (PreviewTool->GetAnimationPlayState() == ECharacterAnimationPreviewPlayState::PlayingForward)
		{
			PreviewTool->PauseAnimation();
		}
		else
		{
			PreviewTool->PlayAnimation();
		}
	}
	return FReply::Handled();
}

FReply SCharacterAnimationPreviewBar::HandleBackwardClicked()
{
	if (UCharacterAnimationPreviewTool* PreviewTool = GetTool())
	{
		if (PreviewTool->GetAnimationPlayState() == ECharacterAnimationPreviewPlayState::PlayingReverse)
		{
			PreviewTool->PauseAnimation();
		}
		else
		{
			PreviewTool->PlayReverseAnimation();
		}
	}
	return FReply::Handled();
}

FReply SCharacterAnimationPreviewBar::HandleStopClicked()
{
	if (UCharacterAnimationPreviewTool* PreviewTool = GetTool())
	{
		PreviewTool->StopAnimation();
	}
	return FReply::Handled();
}

void SCharacterAnimationPreviewBar::HandleScrubValueChanged(float InTimeSeconds)
{
	if (UCharacterAnimationPreviewTool* PreviewTool = GetTool())
	{
		PreviewTool->ScrubAnimation(InTimeSeconds);
	}
}

void SCharacterAnimationPreviewBar::HandleScrubBegin()
{
	if (UCharacterAnimationPreviewTool* PreviewTool = GetTool())
	{
		PreviewTool->BeginScrubbingAnimation();
	}
}

void SCharacterAnimationPreviewBar::HandleScrubEnd(float InTimeSeconds)
{
	if (UCharacterAnimationPreviewTool* PreviewTool = GetTool())
	{
		PreviewTool->ScrubAnimation(InTimeSeconds);
		PreviewTool->EndScrubbingAnimation();
	}
}

#undef LOCTEXT_NAMESPACE
