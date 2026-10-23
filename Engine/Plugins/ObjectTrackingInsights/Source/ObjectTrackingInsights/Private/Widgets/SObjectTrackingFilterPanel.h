// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class FObjectTrackingSpatialPlotViewExtender;
class SVerticalBox;

/**
 * Panel for the Tracked Objects Spatial layer
 * Controls visibility of categories, events, and related settings.
 */
class SObjectTrackingFilterPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SObjectTrackingFilterPanel)
		: _Extender(nullptr)
	{}
		/**
		 * Source extender for this panel.
		 */
		SLATE_ARGUMENT(FObjectTrackingSpatialPlotViewExtender*, Extender)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	// Trails
	ECheckBoxState GetShowTrailsState() const;
	void OnShowTrailsChanged(ECheckBoxState InState);
	bool IsTrailLengthEnabled() const;
	float GetTrailLength() const;
	void OnTrailLengthChanged(float InValue);

	// Dynamic category / event / property filter lists
	void RebuildDynamicFilters();

	FObjectTrackingSpatialPlotViewExtender* Extender = nullptr;

	TSharedPtr<SVerticalBox> CategoryContainer;
	TSharedPtr<SVerticalBox> EventContainer;
	TSharedPtr<SVerticalBox> PropertyContainer;

	// Filter-set serial as of the last rebuild.
	uint32 CachedFilterSetSerial = 0;
};
