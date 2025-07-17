// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCalibrationGeneratorOptions.h"
#include "MetaHumanCalibrationGeneratorConfig.h"

#include "Style/MetaHumanCalibrationGeneratorStyle.h"

#include "../MetaHumanCalibrationGenerator.h"

#include "SMetaHumanImageViewer.h"
#include "Widgets/Input/SSlider.h"
#include "IDetailsView.h"

#include "CaptureData.h"

class SMetaHumanCalibrationImageViewer : public SCompoundWidget
{
public:

	DECLARE_DELEGATE_OneParam(FFrameSelected, int32);

	SLATE_BEGIN_ARGS(SMetaHumanCalibrationImageViewer)
		: _Style(nullptr)
		{
		}

		SLATE_ARGUMENT(TSharedPtr<FMetaHumanCalibrationGeneratorStyle>, Style)
		SLATE_ARGUMENT(TStrongObjectPtr<UMetaHumanCalibrationGeneratorOptions>, Options)

		SLATE_EVENT(FFrameSelected, FrameSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedPtr<SWindow>& OwningWindow, const TSharedRef<class SDockTab>& OwningTab);
	void SetCaptureData(TWeakObjectPtr<UFootageCaptureData> InCaptureData);
	void SelectCurrentFrame();
	void NextFrame();
	void PreviousFrame();

private:

	void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime);
	
	void UpdateImagePaths(TStrongObjectPtr<UFootageCaptureData> InStrongCaptureData);
	void UpdateImages(const int32 InFrameNumber);

	void OnScrubberValueChanged(float InValue);

	FReply OnFrameSelectedClicked();
	const FSlateBrush* GetSelectFrameButtonImage() const;

	FText HandleTimerTextBlock() const;
	FText HandleFrameTextBlock() const;
	FText HandleFrameRateBlock() const;

	TWeakObjectPtr<UFootageCaptureData> CaptureData;

	TStrongObjectPtr<UMetaHumanCalibrationGeneratorOptions> Options;

	TArray<FString> FirstCameraImages;
	TArray<FString> SecondCameraImages;

	TSharedPtr<SMetaHumanImageViewer> FirstCameraImageViewer;
	TSharedPtr<SMetaHumanImageViewer> SecondCameraImageViewer;

	FSlateBrush FirstCameraImageViewerBrush;
	FSlateBrush SecondCameraImageViewerBrush;

	TStrongObjectPtr<UTexture2D> FirstCameraImageTexture;
	TStrongObjectPtr<UTexture2D> SecondCameraImageTexture;

	TSharedPtr<SSlider> ScrubberSlider;

	TOptional<int32> PendingValueChange;
	FFrameSelected FrameSelected;
};