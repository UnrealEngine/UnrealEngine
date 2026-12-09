// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	 * Serial that changes only when the distinct set of categories / event types / property keys or values grows. The filter
	 * panel compares this to rebuild its checkbox list on set changes without reacting to per-frame position updates.
	 */
	uint32 GetFilterSetSerial() const;

	/** Serial that changes when a session begins or ends, after which session strings from EnumeratePropertyKeys are invalid. */
	uint32 GetSessionSerial() const
	{
		return SessionSerial;
	}

	/** Distinct categories seen in the trace (for building filter checkboxes). */
	void EnumerateCategories(TFunctionRef<void(const FString&)> InCallback) const;
	bool IsCategoryVisible(const FString& InCategory) const;
	void SetCategoryVisible(const FString& InCategory, bool bInVisible);

	/** Distinct event types seen in the trace (for building filter checkboxes). */
	void EnumerateEventTypes(TFunctionRef<void(const FString&)> InCallback) const;
	bool IsEventTypeVisible(const FString& InEventType) const;
	void SetEventTypeVisible(const FString& InEventType, bool bInVisible);

	/**
	 * Distinct property keys and their values seen in the trace (for building filter checkboxes). Keys with too many values
	 * to filter report no values and bTooManyValues.
	 * Objects whose current value of a key is hidden are not drawn. Objects without that key are unaffected.
	 * Keys and values are case-sensitive, interned session strings (equal strings share a pointer) valid until the session ends.
	 */
	void EnumeratePropertyKeys(
		TFunctionRef<void(const TCHAR* /*Key*/, TConstArrayView<const TCHAR*> /*Values*/, bool /*bTooManyValues*/)> InCallback) const;
	bool IsPropertyValueVisible(FStringView InKey, FStringView InValue) const;
	void SetPropertyValueVisible(FStringView InKey, FStringView InValue, bool bInVisible);

	/** Makes every value of this key visible again, e.g. when the key can no longer be filtered. */
	void SetAllPropertyValuesVisible(FStringView InKey);

	/**
	 * Objects at the current time in visible categories with this key / key and value, ignoring property filters. Updated by
	 * EnumerateMarkers. Takes the session strings from EnumeratePropertyKeys.
	 */
	uint32 GetCurrentPropertyValueObjectCount(const TCHAR* InKey, const TCHAR* InValue) const;
	uint32 GetCurrentPropertyKeyObjectCount(const TCHAR* InKey) const;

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

	/** Whether an object is drawn at this time: category and property filters. Caller must hold a session read scope. */
	bool IsObjectVisible(uint64 InWorldId, uint64 InObjectId, const TCHAR* InCategory, double InTime) const;
	bool IsPropertyHidden(const FTrackedObjectProperty& InProperty) const;

	/** Calls InCallback for each property of the object behind this marker, if it's an object marker. Acquires its own session read scope. */
	void EnumerateMarkerProperties(uint64 InMarkerId, TFunctionRef<void(const FTrackedObjectProperty&)> InCallback) const;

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

	struct FHiddenPropertyValue
	{
		FString Key;
		FString Value;
	};

	// Hidden property values; anything else is visible. Usually a handful, checked linearly with a case-sensitive compare
	// to match how the trace distinguishes keys and values.
	TArray<FHiddenPropertyValue> HiddenPropertyValues;

	// Keyed by session string address: interned, so equal strings share an address, and the match is case-sensitive like the
	// filters. (TMap refuses TCHAR* keys to avoid hashing them by address by mistake.)
	struct FCurrentPropertyKeyCounts
	{
		uint32 ObjectCount = 0;
		TMap<const void*, uint32> ValueObjectCounts;
	};

	// Per property key, object counts as of the last EnumerateMarkers.
	TMap<const void*, FCurrentPropertyKeyCounts> CurrentPropertyCounts;

	uint32 SessionSerial = 0;

	struct FMarkerSource
	{
		uint64 WorldId = 0;
		// 0 for event markers.
		uint64 ObjectId = 0;
	};

	// Source object of each marker emitted by the last EnumerateMarkers, indexed by Marker.Id - 1, so the tooltip can query
	// properties on demand instead of every enumeration paying for them. Hit-tested markers come from that same enumeration.
	TArray<FMarkerSource> MarkerSources;
	double MarkerSourcesTime = 0.0;

	// Render customization settings for each category (default when not in the map)
	// Persisted to Insights settings ini
	TMap<FString, FObjectTrackingCategoryRenderSettings> CategoryRenderSettings;
	bool bRenderSettingsLoaded = false;
	bool bRenderSettingsDirty = false;
};
