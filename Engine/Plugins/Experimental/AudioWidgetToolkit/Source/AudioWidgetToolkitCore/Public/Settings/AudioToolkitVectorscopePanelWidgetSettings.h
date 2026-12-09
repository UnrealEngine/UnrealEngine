// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioToolkitAxisGridWidgetSettings.h"
#include "AudioToolkitFillWidgetSettings.h"
#include "AudioToolkitVectorViewerWidgetSettings.h"

#include "AudioToolkitVectorscopePanelWidgetSettings.generated.h"

namespace UE::Audio::WidgetToolkit::VectorscopePanelWidgetSettingsDefaults
{
	constexpr float MinPersistenceMs = 1.0f;
	constexpr float PersistenceMs = 60.0f;
	constexpr float MaxPersistenceMs = 500.0f;
	constexpr bool bShowGrid = true;
}

// UMG / Persistence side structs
USTRUCT(BlueprintType)
struct FAudioToolkitVectorscopePanelWidgetSettings
{
	GENERATED_BODY()

	// Settings for the background layer, drawn behind the trace and grids.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Background")
	FAudioToolkitFillWidgetSettings BackgroundSettings;

	// Settings for the two grid overlays (X and Y axes).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Grid")
	FAudioToolkitAxisGridWidgetSettings GridSettings;

	// Whether the grid overlays are drawn.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Grid")
	bool bShowGrid = UE::Audio::WidgetToolkit::VectorscopePanelWidgetSettingsDefaults::bShowGrid;

	// Settings for the X/Y trace viewer.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewer")
	FAudioToolkitVectorViewerWidgetSettings ViewerSettings;

	// Persistence (view window) in milliseconds the panel requests from its provider. The context menu overrides this live without writing back.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ClampMin = "1.0", ClampMax = "500.0", UIMax = "500.0"))
	float PersistenceMs = UE::Audio::WidgetToolkit::VectorscopePanelWidgetSettingsDefaults::PersistenceMs;

	// Upper bound for PersistenceMs; sizes the provider's capture buffer, so lower values save memory.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float MaxPersistenceMs = UE::Audio::WidgetToolkit::VectorscopePanelWidgetSettingsDefaults::MaxPersistenceMs;
};
