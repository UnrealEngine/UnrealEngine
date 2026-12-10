// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InsightsCore/Widgets/SSegmentedBarGraph.h"

#include "SlateOptMacros.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UE::Insights::SSegmentedBarGraph"

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObservableSegmentArrayPointer::HandleArrayChanged(typename ::UE::Slate::Containers::TObservableArray<FObservableSegmentArrayPointer::SegmentType>::ObservableArrayChangedArgsType Args)
{
	if (TSharedPtr<WidgetType> GraphWidgetOwnerPin = GraphWidgetOwner.Pin())
	{
		GraphWidgetOwnerPin->RequestGraphRefresh();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FSharedObservableSegmentArray::HandleArrayChanged(typename ::UE::Slate::Containers::TObservableArray<FSharedObservableSegmentArray::SegmentType>::ObservableArrayChangedArgsType Args)
{
	if (TSharedPtr<SSegmentedBarGraph> GraphWidgetOwnerPin = GraphWidgetOwner.Pin())
	{
		GraphWidgetOwnerPin->RequestGraphRefresh();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// SSegmentedBarGraph
////////////////////////////////////////////////////////////////////////////////////////////////////

SSegmentedBarGraph::SSegmentedBarGraph()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SSegmentedBarGraph::~SSegmentedBarGraph()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SSegmentedBarGraph::Construct(const FArguments& InArgs)
{
	OnSegmentClicked = InArgs._OnSegmentClicked;
	this->SetSegmentsSource(InArgs.MakeSegmentsSource(this->SharedThis(this)));

	ChildSlot
		[
			SNew(SBorder)
			.Padding(0.0f)
			.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FSlateColor(EStyleColor::Background))
			[
				SAssignNew(HorizontalBox, SHorizontalBox)
			]
		];

	RequestGraphRefresh();
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

void SSegmentedBarGraph::RequestGraphRefresh()
{
	if (HorizontalBox.IsValid())
	{
		HorizontalBox->ClearChildren();

		TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
		for (int32 SegmentIndex = 0; SegmentIndex < Segments.Num(); ++SegmentIndex)
		{
			AddHorizontalSegment(HorizontalBox.ToSharedRef(), SegmentIndex);
		}

		HorizontalBox->Invalidate(EInvalidateWidgetReason::ChildOrder);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SSegmentedBarGraph::AddHorizontalSegment(TSharedRef<SHorizontalBox> Box, int32 SegmentIndex)
{
	Box->AddSlot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(0.0f)
		.FillWidth(TAttribute<float>::CreateSP(this, &SSegmentedBarGraph::GetSegmentSize, SegmentIndex))
		[
			SNew(SBorder)
			.Padding(1.0f)
			.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(this, &SSegmentedBarGraph::GetBorderColor, SegmentIndex)
			.ToolTipText(this, &SSegmentedBarGraph::GetSegmentToolTipText, SegmentIndex)
			[
				SNew(SBorder)
				.Padding(0.0f)
				.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(this, &SSegmentedBarGraph::GetSegmentColor, SegmentIndex)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "NoBorder")
					.ContentPadding(0.0f)
					.IsFocusable(false)
					.VAlign(VAlign_Center)
					.OnClicked(this, &SSegmentedBarGraph::HandleSegmentClicked, SegmentIndex)
					[
						SNew(STextBlock)
						.Margin(FMargin(2.0f, 0.0f))
						.ColorAndOpacity(this, &SSegmentedBarGraph::GetSegmentTextColor, SegmentIndex)
						.Text(this, &SSegmentedBarGraph::GetSegmentText, SegmentIndex)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
				]
			]
		];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

float SSegmentedBarGraph::GetSegmentSize(int32 SegmentIndex) const
{
	TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return 0;
	}
	return static_cast<float>(Segments[SegmentIndex]->GetSize());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SSegmentedBarGraph::GetSegmentText(int32 SegmentIndex) const
{
	TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return FText::GetEmpty();
	}
	return Segments[SegmentIndex]->GetText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SSegmentedBarGraph::GetSegmentToolTipText(int32 SegmentIndex) const
{
	TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return FText::GetEmpty();
	}
	return Segments[SegmentIndex]->GetToolTipText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FSlateColor SSegmentedBarGraph::GetSegmentColor(int32 SegmentIndex) const
{
	TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		FLinearColor Color(0.75f, 0.75f, 0.75f, 1.0f);
		return FSlateColor(Color);
	}
	return FSlateColor(Segments[SegmentIndex]->GetColor());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FSlateColor SSegmentedBarGraph::GetBorderColor(int32 SegmentIndex) const
{
	TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return FSlateColor(FLinearColor::Transparent);
	}
	return FSlateColor(Segments[SegmentIndex]->GetBorderColor());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FSlateColor SSegmentedBarGraph::GetSegmentTextColor(int32 SegmentIndex) const
{
	TArrayView<const TSharedPtr<IBarGraphSegment>> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		FLinearColor Color(0.0f, 0.0f, 0.0f, 1.0f);
		return FSlateColor(Color);
	}
	return FSlateColor(Segments[SegmentIndex]->GetTextColor());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SSegmentedBarGraph::HandleSegmentClicked(int32 SegmentIndex)
{
	return OnSegmentClicked.ExecuteIfBound(SegmentIndex) ? FReply::Handled() : FReply::Unhandled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef LOCTEXT_NAMESPACE
