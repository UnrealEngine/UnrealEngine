// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "ObjectTrackingRenderSettings.generated.h"

/** How the objects of a category are colored on the spatial plot. */
UENUM()
enum class EObjectTrackingCategoryColorMode : uint8
{
	/** Deterministic color hashed from the category name (default). */
	Auto,
	/** A single user-picked color. */
	Manual,
	/** Interpolate ColorNear..ColorFar by each object's distance to the nearest object of a reference category. */
	DistanceFromCategory
};

/** Optional outline shape drawn around each object marker of a category. */
UENUM()
enum class EObjectTrackingMarkerShape : uint8
{
	None,
	Square,
	Circle
};

/** Per-category rendering customization. Absence of an entry means the Category default. */
USTRUCT()
struct FObjectTrackingCategoryRenderSettings
{
	GENERATED_BODY()

	UPROPERTY()
	EObjectTrackingCategoryColorMode ColorMode = EObjectTrackingCategoryColorMode::Auto;

	// Manual mode.
	UPROPERTY()
	FLinearColor ManualColor = FLinearColor::Gray;

	// DistanceFromCategory mode.
	UPROPERTY()
	FString DistanceReferenceCategory;
	UPROPERTY()
	FLinearColor ColorNear = FLinearColor::Green;
	UPROPERTY()
	FLinearColor ColorFar = FLinearColor::Red;
	UPROPERTY()
	float DistanceMin = 5000.0f;   // cm; distances <= Min map fully to ColorNear.
	UPROPERTY()
	float DistanceMax = 10000.0f;  // cm; distances >= Max map fully to ColorFar.

	// Marker shape (drawn as a line-batched outline around the marker, independent of color mode).
	UPROPERTY()
	EObjectTrackingMarkerShape MarkerShape = EObjectTrackingMarkerShape::None;
	UPROPERTY()
	float ShapeSize = 5000.0f;    // cm; square side length or circle radius.
};

/** Persisted form of one category's customization: a single ini array entry, exported/imported as struct text. */
USTRUCT()
struct FObjectTrackingSavedCategoryRenderSettings
{
	GENERATED_BODY()

	UPROPERTY()
	FString Category;

	UPROPERTY()
	FObjectTrackingCategoryRenderSettings Settings;
};

/**
 * Local-user persistence of the per-category render customization, keyed by category name.
 *
 * Uses the shared Insights settings ini (UnrealInsightsSettings.ini) via GConfig, matching how the rest of
 * TraceInsights persists user settings (see Insights/InsightsSettings.cpp). This works identically in the
 * editor's Insights and in the standalone UnrealInsights program.
 */
namespace UE::ObjectTrackingInsights::RenderSettings
{
	/** Loads all saved per-category settings, replacing the contents of OutSettings. */
	void Load(TMap<FString, FObjectTrackingCategoryRenderSettings>& OutSettings);

	/** Saves the given per-category settings, overwriting any previously saved set. Returns false if nothing was written. */
	bool Save(const TMap<FString, FObjectTrackingCategoryRenderSettings>& InSettings);
}
