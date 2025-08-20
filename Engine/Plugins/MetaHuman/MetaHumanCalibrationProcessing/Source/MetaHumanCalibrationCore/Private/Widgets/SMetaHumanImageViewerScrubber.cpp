// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMetaHumanImageViewerScrubber.h"
#include "Widgets/SOverlay.h"

class SMetaHumanImageViewerStateVisualizer : public SLeafWidget
{
public:

	SLATE_BEGIN_ARGS(SMetaHumanImageViewerStateVisualizer)
		: _ProgressBarHeight(10.0f)
		, _FrameStateProvider(nullptr)
		{
		}

		SLATE_ARGUMENT(float, ProgressBarHeight)
		SLATE_ARGUMENT(IFrameStateProvider*, FrameStateProvider)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArguments)
	{
		ProgressBarHeight = InArguments._ProgressBarHeight;
		FrameStateProvider = InArguments._FrameStateProvider;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(0.0, ProgressBarHeight);
	}

private:

	int32 OnPaint(const FPaintArgs& InArgs,
				  const FGeometry& InAllottedGeometry,
				  const FSlateRect& InCullingRect,
				  FSlateWindowElementList& OutDrawElements,
				  int32 InLayerId,
				  const FWidgetStyle& InWidgetStyle,
				  bool bInParentEnabled) const
	{
		if (!FrameStateProvider)
		{
			return InLayerId;
		}

		const TMap<int32, EFrameState::Type>& FrameStates = FrameStateProvider->GetFrameStates();
		int32 NumberOfFrames = FrameStateProvider->GetNumberOfFrames();

		if (FrameStates.IsEmpty() || NumberOfFrames <= 1)
		{
			return InLayerId;
		}

		++InLayerId;

		float BlockSize = InAllottedGeometry.Size.X / (NumberOfFrames - 1);

		for (const TPair<int32, EFrameState::Type>& FrameStatePair : FrameStates)
		{
			FLinearColor Color = FrameStatePair.Value == EFrameState::Ok ?
				FLinearColor(0.07059, 0.32941, 0.07059) : // Greenish
				FLinearColor(0.32941, 0.07059, 0.07059); // Redish

			float ActualDrawSize = BlockSize;
			if (FrameStatePair.Key == 0 || FrameStatePair.Key == (NumberOfFrames - 1))
			{
				ActualDrawSize *= 0.5;
			}

			float DrawLocationX = BlockSize * FrameStatePair.Key;
			if (FrameStatePair.Key != 0)
			{
				DrawLocationX -= BlockSize / 2;
			}

			DrawLocationX = FMath::Clamp(DrawLocationX, 0.0f, InAllottedGeometry.Size.X);

			FSlateDrawElement::MakeBox(
				OutDrawElements,
				InLayerId,
				InAllottedGeometry.ToPaintGeometry(FVector2f(ActualDrawSize, ProgressBarHeight), FSlateLayoutTransform(FVector2f(DrawLocationX, 0.0))),
				FCoreStyle::Get().GetBrush("WhiteBrush"),
				ESlateDrawEffect::NoPixelSnapping,
				Color
			);
		}

		return InLayerId;
	}

	float ProgressBarHeight;
	IFrameStateProvider* FrameStateProvider;
};

void SMetaHumanImageViewerScrubber::Construct(const FArguments& InArgs)
{
	NumberOfFrames = InArgs._NumberOfFrames;

	TSharedRef<SOverlay> OverlayWidget =
		SNew(SOverlay)
		+ SOverlay::Slot()
		.VAlign(VAlign_Center)
		[
			SAssignNew(Scrubber, SSlider)
			.ToolTipText(InArgs._ToolTipText)
			.Style(InArgs._Style)
			.OnValueChanged(InArgs._OnValueChanged)
			.SliderBarColor(FLinearColor::Black)
			.IsEnabled(true)
			.IsFocusable(false)
			.MouseUsesStep(true)
			.StepSize(1.f)
			.Value(0.f)
			.MinValue(0.f)
			.MaxValue(0.f)
			.Orientation(Orient_Horizontal)
			.PreventThrottling(true)
		];

	if (InArgs._AllowVisualization)
	{
		OverlayWidget->AddSlot()
		.Padding(2.0f, 0.0f, 2.0f, 0.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SMetaHumanImageViewerStateVisualizer)
			.ProgressBarHeight(InArgs._Style->BarThickness)
			.FrameStateProvider(this)
		];
	}

	ChildSlot
		[
			OverlayWidget
		];
}

void SMetaHumanImageViewerScrubber::SetNumberOfFrames(int32 InNumberOfFrames)
{
	NumberOfFrames = InNumberOfFrames;
}

void SMetaHumanImageViewerScrubber::SetFrameStates(const TMap<int32, EFrameState::Type>& InFrameState)
{
	FrameStates = InFrameState;
}

void SMetaHumanImageViewerScrubber::SetFrameState(int32 InFrameNumber, EFrameState::Type InFrameState)
{
	FrameStates.Add(InFrameNumber, InFrameState);
}

void SMetaHumanImageViewerScrubber::RemoveFrameState(int32 InFrameNumber)
{
	FrameStates.Remove(InFrameNumber);
}

void SMetaHumanImageViewerScrubber::RemoveFrameStates()
{
	FrameStates.Empty();
}

float SMetaHumanImageViewerScrubber::GetValue() const
{
	return Scrubber->GetValue();
}

void SMetaHumanImageViewerScrubber::SetValue(float InValue)
{
	float ClampedValue = FMath::Clamp(InValue, Scrubber->GetMinValue(), Scrubber->GetMaxValue());
	Scrubber->SetValue(ClampedValue);
}

void SMetaHumanImageViewerScrubber::SetMinAndMaxValues(float InMinValue, float InMaxValue)
{
	Scrubber->SetMinAndMaxValues(InMinValue, InMaxValue);
}

int32 SMetaHumanImageViewerScrubber::GetNumberOfFrames() const
{
	return NumberOfFrames;
}

const TMap<int32, EFrameState::Type>& SMetaHumanImageViewerScrubber::GetFrameStates() const
{
	return FrameStates;
}


FReply SMetaHumanImageViewerScrubber::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return Scrubber->OnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply SMetaHumanImageViewerScrubber::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return Scrubber->OnMouseButtonUp(InGeometry, InMouseEvent);
}

void SMetaHumanImageViewerScrubber::OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent)
{
	Scrubber->OnMouseCaptureLost(InCaptureLostEvent);
}

FReply SMetaHumanImageViewerScrubber::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return Scrubber->OnMouseMove(InGeometry, InMouseEvent);
}