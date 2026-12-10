// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommonVideoPlayerCustomization.h"
#include "CommonVideoPlayer.h"
#include "DetailWidgetRow.h"
#include "EditorWidgetsModule.h"
#include "Widgets/Input/SButton.h"
#include "DetailLayoutBuilder.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Modules/ModuleManager.h"

float VideoPlayerPreviewStepSize = 0.25f;
FAutoConsoleVariableRef CVarVideoPlayerPreviewStepSize(
	TEXT("CommonUI.VideoPlayer.PreviewStepSize"),
	VideoPlayerPreviewStepSize,
	TEXT(""));

TSharedRef<IDetailCustomization> FCommonVideoPlayerCustomization::MakeInstance()
{
	return MakeShareable(new FCommonVideoPlayerCustomization());
}

void FCommonVideoPlayerCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayout.GetObjectsBeingCustomized(Objects);
	if (Objects.Num() != 1)
	{
		return;
	}
	VideoPlayer = Cast<UCommonVideoPlayer>(Objects[0].Get());
	if (!VideoPlayer.IsValid())
	{
		return;
	}
	
	FTransportControlArgs TransportControlArgs;
	TransportControlArgs.OnBackwardEnd.BindSP(this, &FCommonVideoPlayerCustomization::HandleGoToStartClicked);
	TransportControlArgs.OnBackwardStep.BindSP(this, &FCommonVideoPlayerCustomization::HandleBackwardStep);
	TransportControlArgs.OnBackwardPlay.BindSP(this, &FCommonVideoPlayerCustomization::HandleReverseClicked);
	TransportControlArgs.OnForwardPlay.BindSP(this, &FCommonVideoPlayerCustomization::HandlePlayClicked);
	TransportControlArgs.OnForwardStep.BindSP(this, &FCommonVideoPlayerCustomization::HandleForwardStep);
	TransportControlArgs.OnForwardEnd.BindSP(this, &FCommonVideoPlayerCustomization::HandleGoToEndClicked);
	TransportControlArgs.OnGetPlaybackMode.BindSP(this, &FCommonVideoPlayerCustomization::GetPlaybackMode);

	TransportControlArgs.WidgetsToCreate.Emplace(ETransportControlWidgetType::BackwardEnd);
	TransportControlArgs.WidgetsToCreate.Emplace(ETransportControlWidgetType::BackwardStep);
	TransportControlArgs.WidgetsToCreate.Emplace(ETransportControlWidgetType::BackwardPlay);
	TransportControlArgs.WidgetsToCreate.Emplace(ETransportControlWidgetType::ForwardPlay);
	TransportControlArgs.WidgetsToCreate.Emplace(ETransportControlWidgetType::ForwardStep);
	TransportControlArgs.WidgetsToCreate.Emplace(ETransportControlWidgetType::ForwardEnd);
	TransportControlArgs.WidgetsToCreate.Emplace(FOnMakeTransportWidget::CreateSP(this, &FCommonVideoPlayerCustomization::HandleCreateMuteToggleWidget));

	FEditorWidgetsModule& EditorWidgetsModule = FModuleManager::Get().LoadModuleChecked<FEditorWidgetsModule>(TEXT("EditorWidgets"));

	IDetailCategoryBuilder& VideoPlayerCategory = DetailLayout.EditCategory(TEXT("VideoPlayer"));
	VideoPlayerCategory.AddCustomRow(FText::FromString(TEXT("Video Controls"))).WholeRowContent()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(10.f, 0.f, 0.f, 0.f)
			.AutoWidth()
			[
				EditorWidgetsModule.CreateTransportControl(TransportControlArgs)
			]
			+ SHorizontalBox::Slot()
			.Padding(10.f, 0.f, 4.f, 0.f)
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SNumericEntryBox<float>)
					.AllowSpin(false)
					.MinValue(0.f)
					.MaxValue(this, &FCommonVideoPlayerCustomization::GetMaxPlaybackTimeValue)
					.Value(this, &FCommonVideoPlayerCustomization::GetPlaybackTimeValue)
					.OnValueCommitted(this, &FCommonVideoPlayerCustomization::HandlePlaybackTimeCommitted)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &FCommonVideoPlayerCustomization::GetMaxPlaybackTimeText)
				]
			]	
		];
}

// The weak player can go stale while the details panel is still alive (e.g. the previewed widget is recreated on a Blueprint
// recompile), so every handler and attribute getter below checks it before use.

FReply FCommonVideoPlayerCustomization::HandlePlayClicked()
{
	UCommonVideoPlayer* Player = VideoPlayer.Get();
	if (!Player)
	{
		return FReply::Handled();
	}

	if (Player->IsPlaying() && Player->GetPlaybackRate() > 0.f)
	{
		Player->Pause();
	}
	else
	{
		Player->Play();
	}
	
	return FReply::Handled();
}

FReply FCommonVideoPlayerCustomization::HandleGoToStartClicked()
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->Seek(0.f);
	}
	return FReply::Handled();
}

FReply FCommonVideoPlayerCustomization::HandleBackwardStep()
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->Seek(Player->GetPlaybackTime() - VideoPlayerPreviewStepSize);
	}
	return FReply::Handled();
}

FReply FCommonVideoPlayerCustomization::HandleForwardStep()
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->Seek(Player->GetPlaybackTime() + VideoPlayerPreviewStepSize);
	}
	return FReply::Handled();
}

FReply FCommonVideoPlayerCustomization::HandleGoToEndClicked()
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->Seek(Player->GetVideoDuration());
	}
	return FReply::Handled();
}

FReply FCommonVideoPlayerCustomization::HandlePauseClicked()
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->Pause();
	}
	return FReply::Handled();
}

FReply FCommonVideoPlayerCustomization::HandleReverseClicked()
{
	UCommonVideoPlayer* Player = VideoPlayer.Get();
	if (!Player)
	{
		return FReply::Handled();
	}

	if (Player->IsPlaying() && Player->GetPlaybackRate() < 0.f)
	{
		Player->Pause();
	}
	else
	{
		Player->Reverse();
	}

	return FReply::Handled();
}

EPlaybackMode::Type FCommonVideoPlayerCustomization::GetPlaybackMode() const
{
	const UCommonVideoPlayer* Player = VideoPlayer.Get();
	if (Player && Player->IsPlaying())
	{
		return Player->GetPlaybackRate() > 0.f ? EPlaybackMode::PlayingForward : EPlaybackMode::PlayingReverse;
	}
	return EPlaybackMode::Stopped;
}

TOptional<float> FCommonVideoPlayerCustomization::GetMaxPlaybackTimeValue() const
{
	const UCommonVideoPlayer* Player = VideoPlayer.Get();
	return Player ? TOptional<float>(Player->GetVideoDuration()) : TOptional<float>();
}

TOptional<float> FCommonVideoPlayerCustomization::GetPlaybackTimeValue() const
{
	const UCommonVideoPlayer* Player = VideoPlayer.Get();
	return Player ? TOptional<float>(Player->GetPlaybackTime()) : TOptional<float>();
}

void FCommonVideoPlayerCustomization::HandlePlaybackTimeCommitted(float NewTime, ETextCommit::Type)
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->Seek(NewTime);
		Player->Pause();
	}
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Mouse);
}

FText FCommonVideoPlayerCustomization::GetMaxPlaybackTimeText() const
{
	const UCommonVideoPlayer* Player = VideoPlayer.Get();
	return Player ? FText::FromString(FString::Printf(TEXT(" / %.1f"), Player->GetVideoDuration())) : FText::GetEmpty();
}

TSharedRef<SWidget> FCommonVideoPlayerCustomization::HandleCreateMuteToggleWidget() const
{
	return SNew(SButton)
		.OnClicked(this, &FCommonVideoPlayerCustomization::HandleToggleMuteClicked)
		.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image(this, &FCommonVideoPlayerCustomization::GetMuteToggleIcon)
		];
}

const FSlateBrush* FCommonVideoPlayerCustomization::GetMuteToggleIcon() const
{
	static const FVolumeControlStyle VolumeStyle = FAppStyle::GetWidgetStyle<FVolumeControlStyle>(TEXT("VolumeControl"));
	const UCommonVideoPlayer* Player = VideoPlayer.Get();
	return (Player && Player->IsMuted()) ? &VolumeStyle.MutedImage : &VolumeStyle.HighVolumeImage;
}

FReply FCommonVideoPlayerCustomization::HandleToggleMuteClicked() const
{
	if (UCommonVideoPlayer* Player = VideoPlayer.Get())
	{
		Player->SetIsMuted(!Player->IsMuted());
	}
	return FReply::Handled();
}
