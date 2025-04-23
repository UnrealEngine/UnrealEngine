// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "Internationalization/Text.h"
#include "Misc/Optional.h"

class IMediaStreamPlayer;
class UMediaPlayer;
class UMediaStream;

namespace UE::MediaViewer::Private
{

class FMediaSourceImageViewer;
	
class SMediaSourceOverlay : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SMediaSourceOverlay, SCompoundWidget)

	SLATE_BEGIN_ARGS(SMediaSourceOverlay)
		{}
	SLATE_END_ARGS()

public:
	virtual ~SMediaSourceOverlay() override = default;

	void Construct(const FArguments& InArgs, const TSharedRef<FMediaSourceImageViewer>& InImageViewer);

protected:
	TWeakPtr<FMediaSourceImageViewer> ImageViewerWeak;
	TOptional<float> FrameRateFloat;
	mutable TOptional<FText> TotalFrames;
	mutable TOptional<FText> TotalTime;

	UMediaStream* GetMediaStream() const;

	IMediaStreamPlayer* GetMediaStreamPlayer() const;

	UMediaPlayer* GetMediaPlayer() const;

	void TrySetFrameRate();

	TSharedRef<SWidget> CreateSlider();

	TSharedRef<SWidget> CreateControls();

	FText GetCurrentFrame() const;
	FText GetTotalFrames() const;

	FText GetCurrentTime() const;
	FText GetTotalTime() const;

	bool Rewind_IsEnabled() const;
	FReply Rewind_OnClicked();

	bool Reverse_IsEnabled() const;
	FReply Reverse_OnClicked();

	bool StepBack_IsEnabled() const;
	FReply StepBack_OnClicked();

	bool Play_IsEnabled() const;
	EVisibility Play_GetVisibility() const;
	FReply Play_OnClicked();

	bool Pause_IsEnabled() const;
	EVisibility Pause_GetVisibility() const;
	FReply Pause_OnClicked();

	bool StepForward_IsEnabled() const;
	FReply StepForward_OnClicked();

	bool Forward_IsEnabled() const;
	FReply Forward_OnClicked();
};

} // UE::MediaViewer::Private