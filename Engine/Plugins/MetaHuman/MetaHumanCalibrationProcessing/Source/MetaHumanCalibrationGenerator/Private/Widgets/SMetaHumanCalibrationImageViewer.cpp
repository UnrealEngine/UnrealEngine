// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCalibrationImageViewer.h"

#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SSpacer.h"

#include "ImageUtils.h"
#include "ImgMediaSource.h"
#include "ImageSequenceUtils.h"
#include "Engine/Texture2D.h"

#include "Framework/Application/SlateApplication.h"

#include "ParseTakeUtils.h"

namespace UE::MetaHuman::Private
{

void CreateImageViewer(TSharedPtr<SMetaHumanImageViewer>& InImageViewer,
					   FSlateBrush& InImageSlateBrush)
{
	InImageViewer = SNew(SMetaHumanImageViewer);
	InImageViewer->SetImage(&InImageSlateBrush);
	InImageViewer->SetNonConstBrush(&InImageSlateBrush);
	InImageSlateBrush.SetUVRegion(FBox2f{ FVector2f{ 0.0f, 0.0f }, FVector2f{ 1.0f, 1.0f } });
	InImageViewer->OnViewChanged.AddLambda([&](FBox2f InUV) // Lambda that reacts to inputs in the image viewer, used for zooming and panning
	{
		InImageSlateBrush.SetUVRegion(InUV);
	});
}

void UpdateImagePaths(TObjectPtr<UImgMediaSource> InImgMediaSource,
					  TArray<FString>& InImagePaths)
{
	FString ImageDirectoryPath;
	TArray<FString> ImageNames;

	FImageSequenceUtils::GetImageSequencePathAndFilesFromAsset(InImgMediaSource, ImageDirectoryPath, ImageNames);

	for (FString ImageName : ImageNames)
	{
		InImagePaths.Add(FPaths::Combine(ImageDirectoryPath, ImageName));
	}
}

void UpdateImage(const FString& InFramePath,
				 TSharedPtr<SMetaHumanImageViewer>& InImageViewer,
				 FSlateBrush& InImageSlateBrush,
				 TStrongObjectPtr<UTexture2D>& InImageTexture)
{
	InImageTexture.Reset(FImageUtils::ImportFileAsTexture2D(InFramePath));

	InImageSlateBrush.SetResourceObject(InImageTexture.Get());
	InImageSlateBrush.SetImageSize(FVector2D(InImageTexture->GetSizeX() / 4, InImageTexture->GetSizeY() / 4));
	InImageSlateBrush.DrawAs = ESlateBrushDrawType::Image;

	InImageViewer->ResetView();
}

FString GetStringFromTimespan(const FTimespan& InTimespan)
{
	FString Result;
	if (InTimespan.GetHours() == 0)
	{
		Result = InTimespan.ToString(TEXT("%m:%s.%f"));
	}
	else
	{
		Result = InTimespan.ToString();
	}

	// Deleting + or - at the beginning of the string
	Result.RemoveAt(0, 1);

	return Result;
}

}

#define LOCTEXT_NAMESPACE "MetaHumanCalibrationImageViewer"

void SMetaHumanCalibrationImageViewer::Construct(const FArguments& InArgs, const TSharedPtr<SWindow>& OwningWindow, const TSharedRef<class SDockTab>& OwningTab)
{
	TSharedPtr<FMetaHumanCalibrationGeneratorStyle> Style = InArgs._Style;
	FrameSelected = InArgs._FrameSelected;
	Options = InArgs._Options;

	FirstCameraImageViewer = SNew(SMetaHumanImageViewer);
	UE::MetaHuman::Private::CreateImageViewer(FirstCameraImageViewer, FirstCameraImageViewerBrush);

	SecondCameraImageViewer = SNew(SMetaHumanImageViewer);
	UE::MetaHuman::Private::CreateImageViewer(SecondCameraImageViewer, SecondCameraImageViewerBrush);

	TSharedPtr<SVerticalBox> MainWidget = 
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		[
			SNew(SBox)
			.Padding(FMargin(4.f))
			[
				SNew(SBorder)
				.Padding(FMargin(0))
				.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(0.5f)
					[
						FirstCameraImageViewer.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					.FillWidth(0.5f)
					[
						SecondCameraImageViewer.ToSharedRef()
					]
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f, 0.0f, 0.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.ForegroundColor(FLinearColor::Gray)
			.Padding(6.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					.VAlign(VAlign_Bottom)
					[
						SAssignNew(ScrubberSlider, SSlider)
						.Style(&Style->GetWidgetStyle<FSliderStyle>("MetaHumanCalibrationGeneratorWindow.Scrubber"))
						.SliderBarColor(FLinearColor::Black)
						.IsEnabled(true)
						.MouseUsesStep(true)
						.StepSize(1.f)
						.Value(0.f)
						.MinValue(0.f)
						.MaxValue(0.f)
						.OnValueChanged(this, &SMetaHumanCalibrationImageViewer::OnScrubberValueChanged)
						.Orientation(Orient_Horizontal)
						.PreventThrottling(true)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 2.0f, 0.0f, 0.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.Padding(2.0f)
					.AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "DetailsView.NameAreaButton")
						.Text(LOCTEXT("SelectFrame", "Select"))
						.HAlign(HAlign_Center)
						.OnClicked(this, &SMetaHumanCalibrationImageViewer::OnFrameSelectedClicked)
						[
							SNew(SImage)
							.Image(this, &SMetaHumanCalibrationImageViewer::GetSelectFrameButtonImage)
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.Padding(8.0f, 0.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SSpacer)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCalibrationImageViewer::HandleTimerTextBlock)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(12.0f, 0.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCalibrationImageViewer::HandleFrameTextBlock)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(12.0f, 0.0f, 0.0f, 0.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SMetaHumanCalibrationImageViewer::HandleFrameRateBlock)
					]
				]
			]
		];

	ChildSlot
		[
			MainWidget.ToSharedRef()
		];

	SetCanTick(true);
}

void SMetaHumanCalibrationImageViewer::SetCaptureData(TWeakObjectPtr<UFootageCaptureData> InCaptureData)
{
	CaptureData = MoveTemp(InCaptureData);

	if (TStrongObjectPtr<UFootageCaptureData> StrongCaptureData = CaptureData.Pin())
	{
		if (StrongCaptureData->ImageSequences.Num() == 2)
		{
			UpdateImagePaths(StrongCaptureData);
			UpdateImages(0);
		}
	}
}

void SMetaHumanCalibrationImageViewer::SelectCurrentFrame()
{
	OnFrameSelectedClicked();
}

void SMetaHumanCalibrationImageViewer::NextFrame()
{
	int32 CurrentFrame = FMath::Floor(ScrubberSlider->GetValue());
	ScrubberSlider->SetValue(++CurrentFrame);
}

void SMetaHumanCalibrationImageViewer::PreviousFrame()
{
	int32 CurrentFrame = FMath::Floor(ScrubberSlider->GetValue());
	ScrubberSlider->SetValue(--CurrentFrame);
}

void SMetaHumanCalibrationImageViewer::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (PendingValueChange.IsSet())
	{
		UpdateImages(PendingValueChange.GetValue());
		PendingValueChange.Reset();
	}
}

void SMetaHumanCalibrationImageViewer::UpdateImagePaths(TStrongObjectPtr<UFootageCaptureData> InStrongCaptureData)
{
	UE::MetaHuman::Private::UpdateImagePaths(InStrongCaptureData->ImageSequences[0], FirstCameraImages);
	UE::MetaHuman::Private::UpdateImagePaths(InStrongCaptureData->ImageSequences[1], SecondCameraImages);

	ScrubberSlider->SetMinAndMaxValues(0.f, FirstCameraImages.Num() - 1);
}

void SMetaHumanCalibrationImageViewer::UpdateImages(const int32 InFrameNumber)
{
	UE::MetaHuman::Private::UpdateImage(FirstCameraImages[InFrameNumber], FirstCameraImageViewer, FirstCameraImageViewerBrush, FirstCameraImageTexture);
	UE::MetaHuman::Private::UpdateImage(SecondCameraImages[InFrameNumber], SecondCameraImageViewer, SecondCameraImageViewerBrush, SecondCameraImageTexture);
}

void SMetaHumanCalibrationImageViewer::OnScrubberValueChanged(float InValue)
{
	int32 Value = FMath::Floor(InValue);
	PendingValueChange = Value;

	// TODO: Think about whether you need to explicitely set focus
	// FSlateApplication::Get().SetKeyboardFocus(this->AsShared());
}

FReply SMetaHumanCalibrationImageViewer::OnFrameSelectedClicked()
{
	int32 CurrentFrame = FMath::Floor(ScrubberSlider->GetValue());

	if (CurrentFrame < 0)
	{
		return FReply::Handled();
	}

	if (Options->SelectedFrames.Contains(CurrentFrame))
	{
		Options->SelectedFrames.Remove(CurrentFrame);
	}
	else
	{
		Options->SelectedFrames.AddUnique(CurrentFrame);
	}

	FrameSelected.ExecuteIfBound(CurrentFrame);
	
	return FReply::Handled();
}

const FSlateBrush* SMetaHumanCalibrationImageViewer::GetSelectFrameButtonImage() const
{
	int32 CurrentFrame = FMath::Floor(ScrubberSlider->GetValue());

	if (Options->SelectedFrames.Contains(CurrentFrame))
	{
		return FAppStyle::GetBrush("Icons.Minus");
	}

	return FAppStyle::GetBrush("Icons.Plus");
}

FText SMetaHumanCalibrationImageViewer::HandleTimerTextBlock() const
{
	if (TStrongObjectPtr<UFootageCaptureData> StrongCaptureData = CaptureData.Pin())
	{
		FFrameNumber FrameNumber(static_cast<int32>(FMath::Floor(ScrubberSlider->GetValue())));
		FFrameNumber LastFrameNumber(FirstCameraImages.Num() - 1);

		FFrameRate FrameRate = ConvertFrameRate(StrongCaptureData->Metadata.FrameRate);

		const double NumberOfSeconds = FrameNumber.Value * FrameRate.AsInterval();
		FTimespan CurrentTime = FTimespan::FromSeconds(NumberOfSeconds);

		const double DurationInSeconds = LastFrameNumber.Value * FrameRate.AsInterval();
		FTimespan Duration = FTimespan::FromSeconds(DurationInSeconds);

		FString CurrentTimeString = UE::MetaHuman::Private::GetStringFromTimespan(CurrentTime);
		FString DurationString = UE::MetaHuman::Private::GetStringFromTimespan(Duration);

		return FText::Format(LOCTEXT("TimerTextBlock", "{0} / {1}"), FText::FromString(CurrentTimeString), FText::FromString(DurationString));
	}

	return FText();
}

FText SMetaHumanCalibrationImageViewer::HandleFrameTextBlock() const
{
	FFrameNumber FrameNumber(static_cast<int32>(FMath::Floor(ScrubberSlider->GetValue())));
	FFrameNumber LastFrameNumber(FirstCameraImages.Num() - 1);

	return FText::Format(LOCTEXT("FrameTextBlock", "{0} / {1}"), FText::AsNumber(FrameNumber.Value), FText::AsNumber(LastFrameNumber.Value));
}

FText SMetaHumanCalibrationImageViewer::HandleFrameRateBlock() const
{
	if (TStrongObjectPtr<UFootageCaptureData> StrongCaptureData = CaptureData.Pin())
	{
		return ConvertFrameRate(StrongCaptureData->Metadata.FrameRate).ToPrettyText();
	}

	return FText();
}

#undef LOCTEXT_NAMESPACE