// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "IObjectTrackingProvider.h"
#include "ObjectTrackingRenderSettings.h"

class FTooltipDrawState;

namespace UE::Geometry
{
	template<typename PointDataType, typename RealType> class TPointHashGrid3;
}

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

	/** Per-category render settings. */
	const FObjectTrackingCategoryRenderSettings& GetCategoryRenderSettings(const FString& InCategory) const;

	/**
	 * Updates a category's render customization. Changes are applied live, in memory, but not saved.
	 * To persist changes, see: SaveCategoryRenderSettings().
	 */
	void SetCategoryRenderSettings(const FString& InCategory, const FObjectTrackingCategoryRenderSettings& InSettings);

	/** Persists the render customization if it has unsaved changes. */
	void SaveCategoryRenderSettings();

	/** Clears all persisted per-category render customization, reverting every category to its defaults. */
	void ResetAllCategoryRenderSettings();

private:
	bool IsCategoryVisibleByName(const TCHAR* InCategory) const;
	bool IsEventTypeVisibleByName(const TCHAR* InEventType) const;

	/** Render-settings override for a category by name (no FString allocation), or nullptr when it uses defaults. */
	const FObjectTrackingCategoryRenderSettings* FindCategoryRenderSettings(const TCHAR* InCategory) const;

	struct FRefObjectLocation
	{
		uint64 ObjectId;
		FVector Location;
	};
	/** Point data is an index into FRefCategoryLocations::Locations. */
	using FRefLocationGrid = UE::Geometry::TPointHashGrid3<int32, double>;

	struct FRefCategoryLocations
	{
		TArray<FRefObjectLocation> Locations;

		/** Hash grid over Locations, or null when there are too few locations to be worth one. Held by pointer because the grid is not movable. */
		TUniquePtr<FRefLocationGrid> Grid;
	};
	using FRefLocationsCache = TMap<FString, FRefCategoryLocations>;

	/**
	 * Resolves the draw color for a single object given its category's render settings.
	 * RefLocationsCache is a per-world, per-enumeration scratch map (reference-category name -> object locations at
	 * CurrentTime, plus a spatial grid over them) populated lazily so each reference category is enumerated at most once
	 * per world per enumeration pass.
	 */
	FLinearColor ResolveObjectColor(uint64 InWorldId, double InCurrentTime, uint64 InObjectId, const TCHAR* InCategory,
		const FVector& InLocation, FRefLocationsCache& RefLocationsCache) const;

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

	// Render customization settings for each category (default when not in the map)
	// Persisted to Insights settings ini
	TMap<FString, FObjectTrackingCategoryRenderSettings> CategoryRenderSettings;
	bool bRenderSettingsLoaded = false;
	bool bRenderSettingsDirty = false;
};
