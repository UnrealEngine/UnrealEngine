// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ObjectMacros.h"

#include "NavigationRewindSettings.generated.h"

/** How the Navigation track draws navmeshes and how much polygon data the selected runtime records. Saved per user. */
UCLASS(Config = EditorPerProjectUserSettings, meta = (DisplayName = "Navigation Insights"))
class UNavigationRewindSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UNavigationRewindSettings();
	virtual void PostInitProperties() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	/**
	 * How long a tile stays tinted red in the viewport after its rebuild finishes, so recent rebuilds stand out.
	 * Dirty area boxes stay visible for the same time and then disappear at once, and the "tiles rebuilt" count uses it as its window.
	 * Measured in recording time, so scrubbing shows the same result at the same moment. 0 turns the tint off. Default 2 s.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "Keep rebuilt tiles red for", ClampMin = "0", Units = "s"))
	double RebuiltTileHold = 2.;

	/** Older navigation history is folded into the shared base state. The memory limit can shorten this span. */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "Keep history (min)", ClampMin = "1", ClampMax = "60"))
	double KeepHistoryMinutes = 10.;

	/** Read window before the cursor for events, dirty sources, rebuild statistics and active issues. It never drops data. */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "History shown (s)", ClampMin = "10", ClampMax = "600"))
	double HistoryShownSeconds = 60.;

	/**
	 * Draw only the navmesh picked in the Navigation details, and hide the other recorded navmeshes, such as other agent sizes.
	 * Turn off to draw every recorded navmesh at once. Default on.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "Draw only the selected navmesh"))
	bool bDrawOnlySelectedNavmesh = true;

	/**
	 * Size of the square around each player or editor camera where navmesh polygons are recorded, in tiles per side.
	 * Larger areas capture more of the map but record more data. Default 5.
	 * Applies to the selected recording runtime through the polygon recording control.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "Polygon area around the player (tiles per side)", ClampMin = "1", ClampMax = "63"))
	int32 PolygonWindowTiles = 5;

	/**
	 * Most polygon data recorded per second. Above it, tile snapshots wait and are recorded in later frames, so large rebuilds
	 * show up with a short delay instead of slowing the game. Default 64 KB/s.
	 * Applies to the selected recording runtime through the polygon recording control.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "Polygon bandwidth limit (KB/s)", ClampMin = "1", ClampMax = "16384"))
	double PolygonBandwidthKB = 64.;

	/** Show the Navigation dropdown in the Rewind Debugger toolbar. Takes effect at once, without restarting the editor. Default on. */
	UPROPERTY(EditAnywhere, Config, Category = Navigation, meta = (DisplayName = "Show Navigation toolbar dropdown", ToolTip = "Show the Navigation dropdown in the Rewind Debugger toolbar"))
	bool bShowToolbarEntry = true;

	/** Viewport cards show their body when on and only their title row when off. Shared by every card and saved per user. Default off. */
	UPROPERTY(Config)
	bool bCardsExpanded = false;

	/** Legacy saved selection. Reported by diagnostics only; sessions never restore it. */
	UPROPERTY(Config)
	uint64 SelectedNavmeshId = 0;

	/** Show chips are separate from the preferences. */
	UPROPERTY(Config)
	int32 Overlays = 31;

	/** Main switch of the Show menu. Off draws nothing in the viewport; the selection is kept. */
	UPROPERTY(Config)
	bool bShowNavigation = true;

	// These display constants have no preferences UI.
	// The navmesh itself draws with the engine navmesh colors. OverlayOpacity scales only the rebuilt tile tint;
	// zero opacity hides all cursor geometry.
	double OverlayOpacity = 0.25;
	// Same meaning as ARecastNavMesh::DrawOffset.
	double DrawZOffset = 10.;
	double KeyframeInterval = 1.;

private:
	void ApplyRecordingLimits(FName PropertyName, EConsoleVariableFlags Priority) const;
};
