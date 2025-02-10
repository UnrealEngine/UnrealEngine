// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SLeafWidget.h"

struct FSlateIMLineGraphData
{
	TArray<FVector2D> NormalizedPoints;
	FLinearColor Color = FLinearColor::White;
	float LineThickness = 1.0f;
	FDoubleRange XViewRange;
	FDoubleRange YViewRange;
	bool bIsStale = false;
};

class SLATEIM_API SImGraph : public SLeafWidget
{
	SLATE_DECLARE_WIDGET(SImGraph, SLeafWidget)
	
public:
	SLATE_BEGIN_ARGS(SImGraph)
		{
		}

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void BeginGraph();
	void EndGraph();

	void AddLineGraph(const TArrayView<FVector2D>& Points, const FLinearColor& LineColor, float LineThickness, const FDoubleRange& XViewRange, const FDoubleRange& YViewRange);
	void AddLineGraph(const TArrayView<double>& Points, const FLinearColor& LineColor, float LineThickness, const FDoubleRange& ViewRange);

private:
	virtual int32 OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;

	FSlateIMLineGraphData& GetNextLineGraph(const FLinearColor& LineColor, float LineThickness, const FDoubleRange& XViewRange, const FDoubleRange& YViewRange);
	
	TArray<FSlateIMLineGraphData> LineGraphs;
};
