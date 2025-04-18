// Copyright Epic Games, Inc. All Rights Reserved.

#include "DetailsPanel/SMediaStreamMediaTrack.h"

#include "IMediaStreamPlayer.h"
#include "MediaPlayer.h"
#include "MediaPlayerEditorModule.h"
#include "MediaStream.h"
#include "Modules/ModuleManager.h"
#include "Styling/StyleColors.h"
#include "Widgets/Layout/SBox.h"

namespace UE::MediaStreamEditor
{

void SMediaStreamMediaTrack::Construct(const FArguments& InArgs, UMediaStream* InMediaStream)
{
	MediaStreamWeak = InMediaStream;

	SetCanTick(true);

	ChildSlot
	[
		SAssignNew(Content, SBox)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			CreateTrack()
		]
	];
}

void SMediaStreamMediaTrack::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);

	UMediaPlayer* MediaPlayer = GetMediaPlayer();
	UMediaPlayer* CurrentMediaPlayer = MediaPlayerWeak.Get();

	if (MediaPlayer != CurrentMediaPlayer)
	{
		Content->SetContent(CreateTrack());
	}
}

UMediaPlayer* SMediaStreamMediaTrack::GetMediaPlayer() const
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

TSharedRef<SWidget> SMediaStreamMediaTrack::CreateTrack()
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

} // UE::MediaStreamEditor
