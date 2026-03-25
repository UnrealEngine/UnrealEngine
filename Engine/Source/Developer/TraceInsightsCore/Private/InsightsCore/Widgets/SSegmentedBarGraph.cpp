// Copyright Epic Games, Inc. All Rights Reserved.

#include "InsightsCore/Widgets/SSegmentedBarGraph.h"

#include "SlateOptMacros.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "UE::Insights::SSegmentedBarGraph"

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

void FSharedObservableSegmentArray::HandleArrayChanged(typename ::UE::Slate::Containers::TObservableArray<IBarGraphSegment>::ObservableArrayChangedArgsType Args)
{
	if (TSharedPtr<SSegmentedBarGraph> GraphOwnerPin = GraphOwner.Pin())
	{
		GraphOwnerPin->RequestGraphRefresh();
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
	SAssignNew(HorizontalBox, SHorizontalBox);
	check(HorizontalBox.IsValid());
	ChildSlot[ HorizontalBox.ToSharedRef() ];

	RequestGraphRefresh();
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

void SSegmentedBarGraph::RequestGraphRefresh()
{
	check(HorizontalBox.IsValid())
	HorizontalBox->ClearChildren();

	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	for (int32 SegmentIndex = 0; SegmentIndex < Segments.Num(); ++SegmentIndex)
	{
		AddHorizontalSegment(HorizontalBox.ToSharedRef(), SegmentIndex);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SSegmentedBarGraph::AddHorizontalSegment(TSharedRef<SHorizontalBox> Box, int32 SegmentIndex)
{
	Box->AddSlot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(0.0f, 0.0f))
		.FillWidth(TAttribute<float>::CreateSP(this, &SSegmentedBarGraph::GetSegmentSize, SegmentIndex))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(TAttribute<FSlateColor>::CreateSP(this, &SSegmentedBarGraph::GetSegmentColor, SegmentIndex))
			.ColorAndOpacity(TAttribute<FLinearColor>::CreateSP(this, &SSegmentedBarGraph::GetSegmentBorderColor, SegmentIndex))
			.ToolTipText(this, &SSegmentedBarGraph::GetSegmentToolTipText, SegmentIndex)
			[
				SNew(STextBlock)
				.ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &SSegmentedBarGraph::GetSegmentTextColor, SegmentIndex))
				.Text(this, &SSegmentedBarGraph::GetSegmentText, SegmentIndex)
			]
		];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

float SSegmentedBarGraph::GetSegmentSize(int32 SegmentIndex) const
{
	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return 0;
	}
	return static_cast<float>(Segments[SegmentIndex].GetSize());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SSegmentedBarGraph::GetSegmentText(int32 SegmentIndex) const
{
	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return FText::GetEmpty();
	}
	return Segments[SegmentIndex].GetText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SSegmentedBarGraph::GetSegmentToolTipText(int32 SegmentIndex) const
{
	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return FText::GetEmpty();
	}
	return Segments[SegmentIndex].GetToolTipText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FSlateColor SSegmentedBarGraph::GetSegmentColor(int32 SegmentIndex) const
{
	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		FLinearColor Color(0.75f, 0.75f, 0.75f, 1.0f);
		return FSlateColor(Color);
	}
	return FSlateColor(Segments[SegmentIndex].GetColor());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FSlateColor SSegmentedBarGraph::GetSegmentTextColor(int32 SegmentIndex) const
{
	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		FLinearColor Color(0.0f, 0.0f, 0.0f, 1.0f);
		return FSlateColor(Color);
	}
	return FSlateColor(Segments[SegmentIndex].GetTextColor());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor SSegmentedBarGraph::GetSegmentBorderColor(int32 SegmentIndex) const
{
	TArrayView<const IBarGraphSegment> Segments = GetSegments();
	if (SegmentIndex < 0 || SegmentIndex >= Segments.Num())
	{
		return FLinearColor(0.56f, 0.56f, 0.56f, 1.0f);
	}
	FLinearColor Color = Segments[SegmentIndex].GetColor();
	Color *= 0.75f;
	Color.A = 1.0f;
	return Color;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef LOCTEXT_NAMESPACE
