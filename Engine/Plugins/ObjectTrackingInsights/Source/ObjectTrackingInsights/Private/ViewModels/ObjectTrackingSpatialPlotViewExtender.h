// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "IObjectTrackingProvider.h"

class FTooltipDrawState;

class FObjectTrackingSpatialPlotViewExtender : public UE::Insights::SpatialProfiler::ISpatialPlotViewExtender
{
public:
	//~ Begin ISpatialPlotViewExtender Interface
	virtual void OnBeginSession(const TraceServices::IAnalysisSession& InAnalysisSession) override;
	virtual void OnEndSession() override;

	virtual FName GetLayerName() const override;
	virtual FText GetLayerDisplayName() const override;

	virtual void EnumerateMarkers(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotMarker&)> InCallback) override;
	virtual void EnumeratePolylines(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotPolyline&)> InCallback) override;

	virtual TOptional<UE::Insights::SpatialProfiler::FSpatialPlotLegend> GetLegend() const override;

	virtual bool AppendTooltip(FTooltipDrawState& InOutTooltip, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const override;
	virtual bool ExtendContextMenu(FMenuBuilder& InOutMenuBuilder, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const override;

	virtual void Tick(const UE::Insights::SpatialProfiler::FSpatialPlotViewExtenderTickParams& InTickParams) override;

	virtual uint32 GetChangeSerial() const override;
	virtual bool HasDataForSession(const TraceServices::IAnalysisSession& InAnalysisSession) const override;
	virtual bool HasControlPanel() const override;
	virtual TSharedPtr<SWidget> CreateControlPanel() override;
	//~ End ISpatialPlotViewExtender Interface

	// Control panel accessors.
	bool GetShowTrails() const { return bShowTrails; }
	void SetShowTrails(bool bInShowTrails);

	float GetTrailLengthSeconds() const { return TrailLengthSeconds; }
	void SetTrailLengthSeconds(float InSeconds);

	/**
	 * Serial that changes only when the distinct set of categories / event types grows. The filter panel compares
	 * this to rebuild its checkbox list on set changes without reacting to per-frame position updates.
	 */
	uint32 GetFilterSetSerial() const;

	/** Distinct categories seen in the trace (for building filter checkboxes). */
	void EnumerateCategories(TFunctionRef<void(const FString&)> InCallback) const;
	bool IsCategoryVisible(const FString& InCategory) const;
	void SetCategoryVisible(const FString& InCategory, bool bInVisible);

	/** Distinct event types seen in the trace (for building filter checkboxes). */
	void EnumerateEventTypes(TFunctionRef<void(const FString&)> InCallback) const;
	bool IsEventTypeVisible(const FString& InEventType) const;
	void SetEventTypeVisible(const FString& InEventType, bool bInVisible);

private:
	bool IsCategoryVisibleByName(const TCHAR* InCategory) const;
	bool IsEventTypeVisibleByName(const TCHAR* InEventType) const;

	const TraceServices::IAnalysisSession* AnalysisSession = nullptr;
	const IObjectTrackingProvider* ObjectTrackingProvider = nullptr;

	double CachedCurrentTraceTime = 0.0;

	uint32 FilterChangeSerial = 0;

	bool bShowTrails = false;
	float TrailLengthSeconds = 10.0f;

	/** Trace-time window (seconds, ending at the current time) during which an event marker is shown. */
	float EventLingerSeconds = 0.5f;

	// Visibility overrides keyed by string; absence means visible (default on).
	TMap<FString, bool> CategoryVisibility;
	TMap<FString, bool> EventTypeVisibility;
};
