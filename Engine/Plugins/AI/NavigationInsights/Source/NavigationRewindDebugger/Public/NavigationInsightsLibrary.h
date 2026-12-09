// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "NavigationInsightsTypes.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "NavigationInsightsLibrary.generated.h"

class IToolsetPermissionProvider;

/**
 * Reads everything Navigation Insights records, and drives polygon recording and selection, through typed structs.
 * Python calls every function as a static function, for example unreal.NavigationInsightsLibrary.get_navmeshes(time) returns the list.
 * Agents call the same functions as tools of the toolset NavigationRewindDebugger.NavigationInsightsLibrary.
 * Recording, trace files and the scrub time belong to URewindDebuggerToolset (unreal.RewindDebuggerToolset).
 *
 * Conventions:
 * - A failed call raises a script error with the reason and returns an empty value. Python raises an exception with the reason,
 *   and a tool call returns the reason as its error. A C++ caller sees the error only inside a script context,
 *   such as FScopedScriptExceptionCapture::CallWithinScriptContext; elsewhere it gets only the empty value.
 * - Every function raises when the Navigation Insights module is not running or the Rewind Debugger is not available.
 *   A function that reads the recording also raises when no Rewind Debugger analysis session is open.
 *   These are the session errors below.
 * - A Time argument is in seconds since the recording started. A negative Time means the rewind cursor time.
 *   A function that takes a Time raises when Time is not a finite number.
 * - A NavmeshId of 0 means "any navmesh" where a function allows it, and otherwise the selected navmesh.
 *   The navmesh errors below: a NavmeshId of 0 with no navmesh selected, a NavmeshId that names no recorded navmesh,
 *   and, for functions that read the state at Time, a recording with no state for the navmesh at Time.
 * - Ids are int64: the recorded uint64 reinterpreted, passed back unchanged.
 * - List functions clamp MaxCount to [1, NavigationInsightsLimits::MaxListCount] and report truncation in the result.
 * - Reading a recording never moves the cursor or changes the selection. Selection functions with a Time of 0 or more do.
 * - A recording that is still loading answers with what it has read so far; poll URewindDebuggerToolset::GetSessionInfo until IsAnalysisComplete.
 * - The toolset is hidden from agents in restricted mode.
 */
UCLASS(MinimalAPI)
class UNavigationInsightsLibrary : public UBlueprintFunctionLibrary, public IToolsetProvider
{
	GENERATED_BODY()

public:
	// Recording control.

	/**
	 * Reads the polygon recording control and what the navigation recording holds. Recording, trace files and the scrub time belong to URewindDebuggerToolset.
	 * The counts stay 0 without an analysis session. Raises when the Navigation Insights module is not running or the Rewind Debugger is not available.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Recording", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsRecordingStatus GetRecordingStatus();

	/**
	 * Turns polygon recording on or off through the control the Details toggle uses.
	 * Returning means the request was accepted; read GetRecordingStatus for the runtime's confirmation.
	 * Raises when the Navigation Insights module is not running, the Rewind Debugger is not available, or the request is not accepted.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Recording", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SetPolygonRecording(bool bEnabled);

	/**
	 * Opens the Rewind Debugger and Details tabs when bOpen is true. When false, removes the navigation drawing and
	 * controls from the viewport without changing settings. Raises when the Navigation Insights module is not running.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Recording", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SetViewsOpen(bool bOpen);

	// Navigation state at a time.

	/** Lists the recorded navmeshes with their agent and world, and their state at Time. Sorted busiest first. Raises the session and Time errors. */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static TArray<FNavigationInsightsNavmesh> GetNavmeshes(double Time, int32 MaxCount = 100);

	/**
	 * Counts dirty, queued, running and rebuilt tiles of one navmesh at Time.
	 * Raises the session, Time and navmesh errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsBuildProgress GetBuildProgress(double Time, int64 NavmeshId);

	/**
	 * Lists the tiles of one navmesh at Time. When bFilterByBounds is true, only tiles whose bounds overlap Bounds in XY count.
	 * Raises the session, Time and navmesh errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsTileList GetTiles(double Time, int64 NavmeshId, ENavigationInsightsTileFilter Filter, bool bFilterByBounds,
		const FBox& Bounds, int32 MaxCount = 100);

	/**
	 * Reads the polygons and links of one recorded tile at Time.
	 * Raises the session, Time and navmesh errors, and when the tile holds no polygons at Time.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsTilePolygons GetTilePolygons(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer,
		int32 MaxPolygons = 256);

	/**
	 * Finds the recorded polygon under a world location at Time.
	 * Raises the session, Time and navmesh errors, and when no recorded polygon is there.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsPolygon FindPolygonAt(double Time, int64 NavmeshId, const FVector& Location);

	/**
	 * Lists the dirty requests of one navmesh up to Time, which show what asked for rebuilds.
	 * Raises the session, Time and navmesh errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsDirtyRequestList GetDirtyRequests(double Time, int64 NavmeshId, bool bUnfinishedOnly, int32 MaxCount = 100);

	/**
	 * Lists the issues raised on one navmesh up to Time.
	 * Raises the session, Time and navmesh errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|State", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsIssueList GetIssues(double Time, int64 NavmeshId, int32 MaxCount = 100);

	// Pathfinding.

	/**
	 * Lists recorded pathfinds oldest first. NavmeshId and WorldId of 0 match any. BeginTime and EndTime bound the pathfind
	 * time; pass a negative BeginTime for no lower bound and a negative EndTime for no upper bound. Skips StartIndex matches.
	 * Raises the session errors, and when a nonzero NavmeshId names no recorded navmesh.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Pathfinding", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsPathfindList GetPathfinds(int64 NavmeshId, int64 WorldId, double BeginTime, double EndTime,
		ENavigationInsightsPathfindFilter Filter, int32 StartIndex, int32 MaxCount = 100);

	/**
	 * Reads one pathfind in full. MaxPoints and MaxCorridor bound the path points and the corridor polygons.
	 * Raises the session errors, and when PathfindId names no recorded pathfind.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Pathfinding", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsPathfindDetails GetPathfindDetails(int64 PathfindId, int32 MaxPoints = 256, int32 MaxCorridor = 256);

	/**
	 * Explains one polygon or link of a pathfind: whether the corridor crossed it, its area, costs and filter exclusion.
	 * Raises the session errors, and when PathfindId names no recorded pathfind.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Pathfinding", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsItemExplanation ExplainPathfindItem(int64 PathfindId, int64 ItemId, bool bIsLink);

	/**
	 * Counts, for the newest MaxPathfinds pathfinds, how many corridor polygons have recorded tile geometry. Newest first.
	 * Raises the session errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Pathfinding", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static TArray<FNavigationInsightsPathTileCoverage> GetPathTileCoverage(int32 MaxPathfinds = 20);

	// Selection. These take the same path as the viewport and the Details panel, so the card and the highlight follow.

	/** Reads what is selected. Raises the session errors. */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static FNavigationInsightsSelection GetSelection();

	/** Selects a navmesh as the Details dropdown does. Raises the session errors, and when NavmeshId is 0 or names no recorded navmesh. */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SelectNavmesh(int64 NavmeshId);

	/**
	 * Selects a polygon as a click in the viewport does: pins its card in the level viewport and highlights it. Moves the cursor to Time first (negative keeps it).
	 * The card lives in the level viewport overlay, which the first call creates. In a running editor, a call made before the overlay exists
	 * raises "The viewport card is not ready"; call again on a later frame (a Slate post-tick callback works).
	 * A headless editor (-nullrhi) has no level viewport, so selection always raises there; read the same data with GetTilePolygons or FindPolygonAt.
	 * Also raises the session, Time and navmesh errors, and when the tile or the polygon is not there at the cursor time.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SelectPolygon(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer, int32 PolygonIndex);

	/**
	 * Selects a tile as a click in the viewport does; see SelectPolygon. Raises the session, Time and navmesh errors,
	 * when the tile is not there at the cursor time, and while the viewport card is not ready.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SelectTile(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer);

	/**
	 * Selects a link by its index in the tile, as a click in the viewport does; see SelectPolygon. Raises the session, Time and navmesh errors,
	 * when the tile or the link is not there at the cursor time, and while the viewport card is not ready.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SelectLink(double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer, int32 LinkIndex);

	/**
	 * Selects a pathfind as a click on its row does: it is drawn, the navmesh is selected and the cursor seeks to its time.
	 * Raises the session errors, and when PathfindId is 0 or names no retained pathfind.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void SelectPathfind(int64 PathfindId);

	/**
	 * Shows one item of a pathfind in the viewport card and selects the card tab (0 Link, 1 Polygon, 2 Connections, 3 Tile,
	 * 4 Dirty, 5 Issues, 6 Pathfind, 7 Endpoints, 8 Path, 9 Repath). ItemIdOrIndex is explained at ENavigationInsightsPathfindItemKind.
	 * Raises the session errors, when PathfindId is 0 or names no retained pathfind, when Kind or CardTab is out of range,
	 * and while the viewport card is not ready.
	 */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void InspectPathfindItem(int64 PathfindId, ENavigationInsightsPathfindItemKind Kind, int64 ItemIdOrIndex, int32 CardTab);

	/** Clears the pathfind and the pinned tile, polygon or link. With bClearNavmesh the navmesh selection is cleared too. Raises the session errors. */
	UFUNCTION(BlueprintCallable, Category = "Navigation Insights|Selection", meta = (AICallable, PythonCallable, AIAccessMode = "Write"))
	static void ClearSelection(bool bClearNavmesh);

	//~ Begin IToolsetProvider Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider Interface
};
