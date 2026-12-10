// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "GameplayDebuggerCategory.h"
#include "NavMesh/RecastNavMesh.h"

class AActor;
class APlayerController;
class FArchive;
class UCanvas;
class UNavigationSystemV1;
class UWorld;

namespace UE::AdaptiveNavigation::Private
{
	struct FGridLayout;
}

/** Top-down panel of the navmesh tiles around the reference (the player's pawn, or a locked location): cell fill is pool state, ring is
 *  build-queue state, plus invoker circles, agent dots, a pool bar and the adaptive counts. Registered as "AdaptiveNavigation". */
class FGameplayDebuggerCategory_AdaptiveNavigation : public FGameplayDebuggerCategory
{
public:
	AIMODULE_API FGameplayDebuggerCategory_AdaptiveNavigation();

	AIMODULE_API virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
	AIMODULE_API virtual void DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) override;
	AIMODULE_API virtual void OnDataPackReplicated(int32 DataPackId) override;

	static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

	/** Appends the world locations of agents inside WorldBounds that no APawn represents; the category walks every pawn itself.
	 *  Broadcast on the game thread from CollectData with a non-null World. A binder removes its handle before its module unloads. */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FGatherAgentLocationsDelegate, const UWorld* /*World*/, const FBox& /*WorldBounds*/
		, TArray<FVector>& /*OutLocations*/);
	static AIMODULE_API FGatherAgentLocationsDelegate OnGatherAgentLocations;

	/** The cells of one collect: CellsPerSide x CellsPerSide cells of TilesPerCell x TilesPerCell tiles over Window, which is
	 *  CellsPerSide * TilesPerCell tiles on each side. Cells are row-major with tile X fastest. A cell of several tiles ORs their flags,
	 *  carries OutOfExtent only when every tile is outside the grid, and keeps their highest significance. */
	struct FCellGrid
	{
		FNavMeshTileGridExtent Window;
		int32 CellsPerSide = 0;
		int32 TilesPerCell = 1;

		/** A square of RequestedSideInTiles tiles centered on CenterTile, capped at MaxWindowSideInTiles, with TilesPerCell chosen so
		 *  CellsPerSide stays at or below MaxCellsPerSide. The side rounds up to whole cells and the origin snaps down, by up to
		 *  TilesPerCell - 1 tiles, to the cell lattice through LatticeOrigin, so cells line up between collects and with MakeCovering. */
		static FCellGrid MakeCentered(int32 RequestedSideInTiles, const FIntPoint& CenterTile, const FIntPoint& LatticeOrigin);

		/** The square window over Extent, centered on it to within a cell, with its origin on the cell lattice through Extent.Origin; a
		 *  side at or past MaxWindowSideInTiles is capped and crops the far edge. */
		static FCellGrid MakeCovering(const FNavMeshTileGridExtent& Extent);

		void Serialize(FArchive& Ar);
		int32 NumCells() const;

		/** True when Window is square and CellsPerSide * TilesPerCell wide, which the cell math below assumes. */
		bool IsConsistent() const;

		/** True when Other's cells line up with this grid's: the same TilesPerCell and origins a whole number of cells apart. */
		bool SharesLattice(const FCellGrid& Other) const;

		/** The cell of the tile at TileIndex in Window.ToIndex order. */
		int32 CellIndexOfTile(int32 TileIndex) const;

		/** Offset from Window.Origin of the cell's first tile. */
		FIntPoint LocalTileOriginOfCell(int32 CellIndex) const;

		FIntPoint FirstTileOfCell(int32 CellIndex) const;

		/** The cell holding Tile, or INDEX_NONE outside Window. */
		int32 CellIndexOfTile(const FIntPoint& Tile) const;
	};

protected:
	/** One collect, as the server sends it. Marker offsets count 1/MarkerUnitsPerTile tile from Window.Origin. */
	struct FRepData
	{
		void Serialize(FArchive& Ar);

		static constexpr int32 MarkerUnitsPerTile = 32;
		static int32 ToMarkerUnits(double TileUnits);
		static double FromMarkerUnits(int32 Units);

		struct FInvokerMarker
		{
			int32 OffsetX = 0;
			int32 OffsetY = 0;
			uint16 GenerationRadius = 0;	// In 1/MarkerUnitsPerTile tile.
			uint8 Priority = 0;				// ENavigationInvokerPriority.
		};

		struct FAgentMarker
		{
			int32 OffsetX = 0;
			int32 OffsetY = 0;
		};

		FString NavDataName;
		FCellGrid Cells;						// The cells CellFlags and CellSignificance describe.
		FNavMeshTileGridExtent GridExtent;		// ARecastNavMesh::GetTileGridExtent, drawn as the extent border.
		float TileSizeUU = 0.f;
		FIntPoint ReferenceTile = FIntPoint::ZeroValue;	// The tile under the reference, for the readout.
		int32 ReferenceOffsetX = 0;				// The reference: the lock point while the lock is on, else the player.
		int32 ReferenceOffsetY = 0;
		int32 PlayerOffsetX = 0;				// The player's pawn, where the heading marker draws.
		int32 PlayerOffsetY = 0;
		float PlayerYawDegrees = 0.f;
		uint8 ReferenceTileFlags = 0;			// ENavMeshTileDebugOverviewFlags of ReferenceTile itself, exact at every zoom.
		uint8 ReferenceTileSignificance = 0;	// 0 while the field is not running.
		uint8 ReferenceTileLayerCount = 0;
		uint8 MaxSignificance = 0;				// Top of the shade scale, FNavMeshTileSignificanceField::GetMaxSignificance; 0 without the field.
		TArray<uint8> CellFlags;			// ENavMeshTileDebugOverviewFlags per cell, Cells.NumCells() entries in Cells' order.
		TArray<uint8> CellSignificance;		// Same size, or empty while the field is not running.
		TArray<FInvokerMarker> Invokers;
		TArray<FAgentMarker> Agents;
		int32 AgentCountBeforeCap = 0;

		// FAdaptiveNavMeshBuildStats and pool copies, valid when the matching flag below is set.
		int32 BuiltCount = 0;
		int32 NotBuiltCount = 0;
		int32 PendingCount = 0;
		int32 BuildingCount = 0;
		int32 ActiveCount = 0;
		int32 PassiveCount = 0;
		int32 DeferredDirtyCount = 0;
		int32 ReleasesLastRefreshInterval = 0;
		int32 PoolHeadroomInSlots = 0;
		int32 SlotsPerBuild = 1;				// Pool slots a build in flight takes, from FAdaptiveNavMeshBuildStats.
		int32 UsedSlots = 0;
		int32 SlotCapacity = 0;
		uint8 LastCoverageTickResult = 0;	// ENavMeshCoverageTickResult.

		// Serialize packs these into one byte.
		bool bHasBuildStates = false;
		bool bHasAdaptiveStats = false;
		bool bHasPoolStats = false;
		bool bReferenceLocked = false;
	};

	/** One zoom step in or out; past the largest fixed step the window is the whole map, centered on the map. */
	void ZoomIn();
	void ZoomOut();
	void ToggleLockedReferenceLocation();

	/** Fills OutPack.Invokers with the cached invokers of NavMesh's agent whose generation circle reaches into Window. NavSys and NavMesh
	 *  are non-null; OutPack.TileSizeUU is already set. */
	static void CollectInvokerMarkers(const UNavigationSystemV1* NavSys, const ARecastNavMesh* NavMesh, const FNavMeshTileGridExtent& Window
		, FRepData& OutPack);

	/** Fills OutPack.Agents with the pawns inside Window and the locations the agent sources append, nearest to the reference first
	 *  when they exceed the cap, and OutPack.AgentCountBeforeCap with the total. World, NavSys and NavMesh are non-null. */
	void CollectAgentMarkers(const UWorld* World, const UNavigationSystemV1* NavSys, const ARecastNavMesh* NavMesh
		, const FNavMeshTileGridExtent& Window, const FVector2D& ReferenceTileSpace, FRepData& OutPack) const;

	/** Copies the counts the panel shows and sets OutPack.bHasAdaptiveStats. */
	static void CopyAdaptiveStats(const FAdaptiveNavMeshBuildStats& Stats, FRepData& OutPack);

	/** [LOCAL] Expires LandedCellTimes older than LandingHighlightSeconds, adds at Now every cell of DataPack that reads built and not in
	 *  flight but did not in the previous pack, then keeps DataPack's cells as the previous pack. Cells compare across packs of the same
	 *  navmesh with the same tiles per cell. */
	void UpdateLandedCells(double Now);

	// DrawData's parts, in draw order. Canvas is non-null; Layout maps DataPack.Cells to the grid on screen.

	/** Fill of the cell at Index in DataPack: outside, active and built hues, else the significance shade when bHasSignificance. */
	FColor CellFillColor(int32 Index, bool bHasSignificance) const;

	/** Cell fills as one tile item per run of equal color on each row, then the per-cell glyphs. */
	void DrawCells(UCanvas* Canvas, const UE::AdaptiveNavigation::Private::FGridLayout& Layout, bool bHasSignificance) const;

	/** The edges of the tile grid extent that fall inside the grid. */
	void DrawExtentBorder(UCanvas* Canvas, const UE::AdaptiveNavigation::Private::FGridLayout& Layout) const;

	/** Invoker circles, agent dots and the reference marker with its heading tick. */
	void DrawMarkers(UCanvas* Canvas, const UE::AdaptiveNavigation::Private::FGridLayout& Layout) const;

	/** The scale bar in the grid's bottom-right corner. */
	void DrawScaleBar(FGameplayDebuggerCanvasContext& CanvasContext, UCanvas* Canvas
		, const UE::AdaptiveNavigation::Private::FGridLayout& Layout) const;

	/** The pool bar at Position, BarWidth wide, and the counts line under it; returns the Y below them. Nothing without pool stats. */
	float DrawPoolBar(FGameplayDebuggerCanvasContext& CanvasContext, UCanvas* Canvas, const FVector2D& Position, float BarWidth) const;

	/** The adaptive counts line at Position and the reference tile line under it. */
	void DrawStatsLines(FGameplayDebuggerCanvasContext& CanvasContext, const FVector2D& Position, bool bHasSignificance) const;

	/** The legend column at Position: one row per cell look, then the marker rows. Canvas is non-null. */
	void DrawLegend(FGameplayDebuggerCanvasContext& CanvasContext, UCanvas* Canvas, const FVector2D& Position, bool bHasSignificance) const;

	FRepData DataPack;

	// The ids BindKeyPress returned in the constructor; DrawData prints their key names.
	int32 ZoomInHandlerId = INDEX_NONE;
	int32 ZoomOutHandlerId = INDEX_NONE;
	int32 LockReferenceHandlerId = INDEX_NONE;

	// [AUTH] Written by the Replicated key handlers and CollectData; defaults on a client.
	int32 ZoomStepIndex = 0;		// Into ZoomStepsInTiles, or WholeMapZoomStep.
	int32 MapSideInTiles = 0;		// Tiles across the map on its longer axis, from the last collect; 0 before the first.
	bool bToggleLockedReferenceLocation = false;
	TOptional<FVector> LockedReferenceLocation;

	// [LOCAL] The landing highlight's memory, filled by OnDataPackReplicated on the drawing instance after each pack that arrived or
	// changed, standalone and listen server included: the previous pack's cells with a built bit each, its navmesh name, and the time
	// every cell was seen turning built, keyed by its first tile. Packs on one lattice (SharesLattice) have origins a whole number of
	// cells apart, so the key names the same cell across them; a changed map extent moves the lattice.
	FCellGrid PreviousCells;
	TBitArray<> PreviousBuiltCells;
	FString PreviousNavDataName;
	TMap<FIntPoint, double> LandedCellTimes;
};

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
