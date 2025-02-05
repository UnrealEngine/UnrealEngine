// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAudioBaseLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanAudioBaseLiveLinkSubjectSettings.h"
#include "MetaHumanAudioBaseLiveLinkSubject.h"

#include "Pipeline/PipelineData.h"

#include "Brushes/SlateColorBrush.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "MetaHumanAudioBaseLiveLinkSubjectMonitorWidget"



// A very simple audio level meter - it aint no VU meter! Just display the maximum PCM amplitude.
// A more useable meter would need to work out db levels and average over time. But this meter is 
// good enough for a simple "microphone working or not" check.

class SMetaHumanAudioLevelWidget : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SMetaHumanAudioLevelWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings);

	virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry,
		const FSlateRect& InWidgetClippingRect, FSlateWindowElementList& OutDrawElements,
		int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool InParentEnabled) const override;

private:

	void OnUpdate(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData);

	float Volume = 0;
};



void SMetaHumanAudioLevelWidget::Construct(const FArguments& InArgs, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings)
{
	InSettings->UpdateDelegate.AddSP(this, &SMetaHumanAudioLevelWidget::OnUpdate);
	InSettings->Subject->SendLatestUpdate();
}

int32 SMetaHumanAudioLevelWidget::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry,
	const FSlateRect& InWidgetClippingRect, FSlateWindowElementList& OutDrawElements,
	int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool InParentEnabled) const
{
	const FSlateColorBrush Brush = FSlateColorBrush(FLinearColor::White);
	const FLinearColor Colour = FLinearColor(0.2, 0.2, 0.2);
	int32 LayerId = InLayerId;

	LayerId = SCompoundWidget::OnPaint(InArgs, InAllottedGeometry, InWidgetClippingRect, OutDrawElements, LayerId, InWidgetStyle, InParentEnabled);
	LayerId++;

	const FVector2f Size = InAllottedGeometry.GetLocalSize();
	const FGeometry Box = InAllottedGeometry.MakeChild(FVector2f(Size.X * Volume, Size.Y), FSlateLayoutTransform(1.f, FVector2f(0, 0)));

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Box.ToPaintGeometry(), &Brush, ESlateDrawEffect::None, Colour);
	LayerId++;

	return LayerId;
}

void SMetaHumanAudioLevelWidget::OnUpdate(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	check(IsInGameThread());

	const UE::MetaHuman::Pipeline::EPipelineExitStatus ExitStatus = InPipelineData->GetExitStatus();
	if (ExitStatus != UE::MetaHuman::Pipeline::EPipelineExitStatus::Unknown)
	{
		Volume = 0;
	}
	else
	{
		const FString AudioPin = TEXT("MediaPlayer.Audio Out");

		const UE::MetaHuman::Pipeline::FAudioDataType& Audio = InPipelineData->GetData<UE::MetaHuman::Pipeline::FAudioDataType>(AudioPin);

		const int32 NumDataItems = Audio.NumSamples * Audio.NumChannels;
		const float* Data = Audio.Data.GetData();

		Volume = 0;
		for (int32 Index = 0; Index < NumDataItems; Index++)
		{
			Volume = FMath::Max(Volume, fabs(Data[Index]));
		}
	}
}



void SMetaHumanAudioBaseLiveLinkSubjectMonitorWidget::Construct(const FArguments& InArgs, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings)
{
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(0, 10, 0, 10)
		.MinHeight(20)
		[
			SNew(SMetaHumanAudioLevelWidget, InSettings)
		]
	];
}

#undef LOCTEXT_NAMESPACE
