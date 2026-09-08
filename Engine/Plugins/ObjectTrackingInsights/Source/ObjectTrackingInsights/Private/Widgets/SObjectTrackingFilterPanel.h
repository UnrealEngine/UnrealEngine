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
		 * The panel re-resolves the live extender on demand from the stored layer name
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

	// Dynamic category / event filter lists
	void RebuildDynamicFilters();

	/** Resolves the live extender from the modular-feature registry by layer name, or nullptr if unregistered. */
	FObjectTrackingSpatialPlotViewExtender* ResolveExtender() const;

	// The panel does not store the extender pointer (the extender is a module member that can be destroyed while
	// this widget is still alive). It records the extender's layer name and re-resolves the extender on demand.
	FName ExtenderLayerName;

	TSharedPtr<SVerticalBox> CategoryContainer;
	TSharedPtr<SVerticalBox> EventContainer;

	// Filter-set serial as of the last rebuild.
	uint32 CachedFilterSetSerial = 0;
};
