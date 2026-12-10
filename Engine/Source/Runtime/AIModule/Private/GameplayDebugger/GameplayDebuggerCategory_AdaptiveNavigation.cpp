// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayDebugger/GameplayDebuggerCategory_AdaptiveNavigation.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU

#include "Algo/Sort.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GlobalRenderResources.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Box2D.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshTileDebugOverview.h"
#include "Serialization/Archive.h"

FGameplayDebuggerCategory_AdaptiveNavigation::FGatherAgentLocationsDelegate FGameplayDebuggerCategory_AdaptiveNavigation::OnGatherAgentLocations;

namespace UE::AdaptiveNavigation::Private
{
	static float RefreshInterval = 0.2f;
	static int32 WindowSizeInTiles = 48;
	static int32 PanelSize = 640;
	static int32 MaxAgents = 512;
	static float Opacity = 0.5f;
	static int32 LandingHighlight = 1;

	static FAutoConsoleVariableRef CVars[] =
	{
		FAutoConsoleVariableRef(TEXT("ai.debug.nav.Adaptive.RefreshInterval"), RefreshInterval
			, TEXT("Seconds between AdaptiveNavigation collects at windows up to 192 tiles across; wider windows collect less often.")),
		FAutoConsoleVariableRef(TEXT("ai.debug.nav.Adaptive.WindowSizeInTiles"), WindowSizeInTiles
			, TEXT("Tiles per side of the AdaptiveNavigation window at creation, snapped to the nearest fixed zoom step (16 to 2048).")),
		FAutoConsoleVariableRef(TEXT("ai.debug.nav.Adaptive.PanelSize"), PanelSize
			, TEXT("Side of the AdaptiveNavigation tile grid in pixels; it shrinks to fit the viewport, down to 120.")),
		FAutoConsoleVariableRef(TEXT("ai.debug.nav.Adaptive.MaxAgents"), MaxAgents
			, TEXT("Most agent markers one AdaptiveNavigation collect replicates; the nearest to the reference are kept.")),
		FAutoConsoleVariableRef(TEXT("ai.debug.nav.Adaptive.Opacity"), Opacity
			, TEXT("Opacity of the AdaptiveNavigation panel and its cell fills, 0 to 1; text and markers stay opaque.")),
		FAutoConsoleVariableRef(TEXT("ai.debug.nav.Adaptive.LandingHighlight"), LandingHighlight
			, TEXT("Edge the AdaptiveNavigation cells that just finished building with a fading white line (1), or not (0).")),
	};

	// Fixed zoom steps, then WholeMapZoomStep, the window FCellGrid::MakeCovering lays over the map. A window wider than MaxCellsPerSide
	// bins its tiles into cells, so the pack and the draw stay bounded; MaxWindowSideInTiles squared is FNavMeshTileGridExtent::MaxAllowedNum,
	// the most GatherTileDebugOverview accepts.
	constexpr int32 ZoomStepsInTiles[] = { 16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1536, 2048 };
	constexpr int32 WholeMapZoomStep = UE_ARRAY_COUNT(ZoomStepsInTiles);
	constexpr int32 MaxCellsPerSide = 192;
	constexpr int32 MaxWindowSideInTiles = 2048;
	static_assert(MaxWindowSideInTiles * MaxWindowSideInTiles <= FNavMeshTileGridExtent::MaxAllowedNum, "the whole-map window must fit the grid cap");

	// Built tiles are green and active ones a brighter step of it, so the pair survives color-vision deficiency; pending and running
	// share the orange and differ by shape.
	const FColor ActiveColor(25, 158, 112);
	const FColor BuiltColor(17, 111, 79);
	const FColor InFlightColor(217, 89, 38);
	const FColor NotBuiltColor(43, 43, 49);
	const FColor OutsideColor(14, 14, 17);
	const FColor PanelColor(12, 12, 16);
	const FColor BarBackgroundColor(38, 38, 44);
	const FColor BorderColor(255, 255, 255, 36);
	const FColor ExtentBorderColor(255, 255, 255, 115);
	const FColor InkColor(255, 255, 255);
	const FColor Ink2Color(195, 194, 183);
	const FColor MutedColor(137, 135, 129);
	const FColor ScaleBarBackdropColor(0, 0, 0, 140);

	// Layout in canvas pixels.
	constexpr float PanelMargin = 16.f;
	constexpr float PanelPadding = 10.f;
	constexpr float TitleHeight = 20.f;
	constexpr float LegendWidth = 168.f;
	constexpr float LegendGap = 8.f;
	constexpr float LegendRowHeight = 17.f;
	constexpr float LegendSwatchSize = 12.f;
	constexpr float PoolBarBlockHeight = 30.f;
	constexpr float StatsBlockHeight = 46.f;
	constexpr float MinGridSize = 120.f;
	constexpr float TitleStatsOffset = 132.f;
	constexpr float PulseRadiansPerSecond = 6.f;
	constexpr float AgentDotTileFraction = 0.3f;
	constexpr float MinAgentDotSize = 3.f;
	constexpr float MaxAgentDotSize = 5.f;
	constexpr float PoolBarTopGap = 8.f;
	constexpr float PoolBarHeight = 10.f;
	constexpr float HeadroomHatchStep = 8.f;
	constexpr float PoolCountsOffset = 160.f;
	constexpr float HeadingLength = 14.f;
	constexpr float MarkerSquareSize = 9.f;
	constexpr float LockCrossHalfLength = 7.f;
	constexpr float ScaleBarMargin = 8.f;
	constexpr float ScaleBarBackdropPadding = 4.f;
	constexpr float ScaleBarBackdropHeight = 18.f;
	constexpr float ScaleBarLabelOffset = 20.f;
	constexpr int32 ScaleBarTileChoices[] = { 10, 20, 50, 100, 200, 500, 1000 };	// The largest that fits ScaleBarMaxFraction of the grid.
	constexpr float ScaleBarMaxFraction = 0.35f;
	constexpr int32 NumSignificanceBands = 8;
	constexpr float MinSideForOutlineGlyphs = 10.f;	// Below this the built-without-layers outline is dropped and the in-flight ring thins.
	constexpr float MinSideForDeferredCorner = 6.f;
	constexpr float MinCellSideForGlyphs = 2.f;	// Below this the glyph pass is skipped.
	constexpr float LandingHighlightSeconds = 1.f;
	constexpr float MinCellSideForLandingEdge = 4.f;	// Below this a landed cell fills instead of edging.
	constexpr int32 LegendSignificanceBands = 4;
	constexpr float LegendSignificanceBandWidth = 3.f;
	constexpr uint8 LegendSignificanceStep = 20;
	constexpr uint8 LegendSignificanceMax = 60;
	constexpr float LegendSwatchPulse = 0.5f;
	constexpr bool bLegendShowsBuildStates = true;
	constexpr float LegendReferenceSwatchSize = 8.f;
	constexpr float LegendCircleRadius = 5.f;
	constexpr float LegendCrossHalfLength = 5.f;
	constexpr float LegendAgentDotSize = 3.f;
	constexpr float LegendTextIndent = 20.f;
	constexpr float MinCircleRadius = 3.f;	// Below this a circle draws as a dot.
	constexpr float PixelsPerCircleSegment = 1.f;	// One segment per pixel of radius, between the two bounds below.
	constexpr int32 MinCircleSegments = 8;
	constexpr int32 MaxCircleSegments = 32;

	// Queued or building. A cell in flight draws a glyph and does not count as landed until its build ends.
	constexpr ENavMeshTileDebugOverviewFlags InFlightFlags = ENavMeshTileDebugOverviewFlags::Pending | ENavMeshTileDebugOverviewFlags::Running;

	/** The fill rule for built: layers present, and the Built state when build states exist, as on a navmesh with progressive build off. */
	static bool IsBuiltCell(ENavMeshTileDebugOverviewFlags Flags, bool bHasBuildStates)
	{
		return EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::HasLayers)
			&& (!bHasBuildStates || EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Built));
	}

	/** Color with its alpha scaled by the Opacity cvar, for the panel background and every fill; text and markers stay opaque. */
	static FColor WithOpacity(const FColor& Color)
	{
		FColor Result = Color;
		Result.A = static_cast<uint8>(FMath::RoundToInt(Color.A * FMath::Clamp(Opacity, 0.f, 1.f)));
		return Result;
	}

	static int32 NearestZoomStepIndex(int32 SizeInTiles)
	{
		int32 BestIndex = 0;
		for (int32 Index = 1; Index < UE_ARRAY_COUNT(ZoomStepsInTiles); ++Index)
		{
			if (FMath::Abs(ZoomStepsInTiles[Index] - SizeInTiles) < FMath::Abs(ZoomStepsInTiles[BestIndex] - SizeInTiles))
			{
				BestIndex = Index;
			}
		}

		return BestIndex;
	}

	/** The largest fixed step narrower than SideInTiles, or 0; the largest step of all when SideInTiles is 0, a map without an extent. */
	static int32 LargestZoomStepBelow(int32 SideInTiles)
	{
		if (SideInTiles <= 0)
		{
			return WholeMapZoomStep - 1;
		}

		int32 Index = 0;
		while (Index + 1 < WholeMapZoomStep && ZoomStepsInTiles[Index + 1] < SideInTiles)
		{
			++Index;
		}

		return Index;
	}

	using FCellGrid = FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid;

	/** Pixel mapping of one drawn FCellGrid: +X world up, +Y world right. Detour tile X grows toward -X world and tile Y toward -Y world,
	 *  so rows run down with tile X and columns run left with tile Y; edges round to whole pixels so neighboring cells share them. */
	struct FGridLayout
	{
		FVector2D GridPosition = FVector2D::ZeroVector;
		float GridSize = 0.f;
		float PixelsPerTile = 0.f;
		FCellGrid Cells;

		float CellSideInPixels() const
		{
			return PixelsPerTile * Cells.TilesPerCell;
		}

		FBox2D Bounds() const
		{
			return FBox2D(GridPosition, GridPosition + FVector2D(GridSize, GridSize));
		}

		/** CellFlags index of the cell at screen Row (down with tile X) and Column (left with tile Y). */
		int32 IndexAt(int32 Row, int32 Column) const
		{
			return (Cells.CellsPerSide - 1 - Column) * Cells.CellsPerSide + Row;
		}

		float RowTop(int32 Row) const
		{
			return FMath::RoundToFloat(GridPosition.Y + Row * CellSideInPixels());
		}

		float ColumnLeft(int32 Column) const
		{
			return FMath::RoundToFloat(GridPosition.X + Column * CellSideInPixels());
		}

		/** Screen rectangle of the tiles from LocalMin to LocalMax (exclusive), in tile coordinates relative to Cells.Window.Origin. */
		FBox2D LocalRectToScreen(const FIntPoint& LocalMin, const FIntPoint& LocalMax) const
		{
			const int32 Width = Cells.Window.Width;
			const FVector2D Min(GridPosition.X + (Width - LocalMax.Y) * PixelsPerTile, GridPosition.Y + LocalMin.X * PixelsPerTile);
			const FVector2D Max(GridPosition.X + (Width - LocalMin.Y) * PixelsPerTile, GridPosition.Y + LocalMax.X * PixelsPerTile);
			return FBox2D(FVector2D(FMath::RoundToFloat(Min.X), FMath::RoundToFloat(Min.Y))
				, FVector2D(FMath::RoundToFloat(Max.X), FMath::RoundToFloat(Max.Y)));
		}

		FBox2D CellRect(int32 Index) const
		{
			const FIntPoint Local = Cells.LocalTileOriginOfCell(Index);
			return LocalRectToScreen(Local, Local + FIntPoint(Cells.TilesPerCell, Cells.TilesPerCell));
		}

		/** Screen position of a continuous tile-space offset from Cells.Window.Origin. */
		FVector2D OffsetToScreen(double TileX, double TileY) const
		{
			return FVector2D(GridPosition.X + (Cells.Window.Width - TileY) * PixelsPerTile, GridPosition.Y + TileX * PixelsPerTile);
		}
	};

	// Canvas helpers. Canvas is non-null: DrawData returns before drawing without one and passes its own to DrawLegend.
	static void FillRect(UCanvas* Canvas, const FVector2D& Position, const FVector2D& Size, const FColor& Color)
	{
		FCanvasTileItem Item(Position, GWhiteTexture, Size, FLinearColor(Color));
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	}

	static void FillRect(UCanvas* Canvas, const FBox2D& Rect, const FColor& Color)
	{
		FillRect(Canvas, Rect.Min, Rect.GetSize(), Color);
	}

	/** Fills Panel except Hole, which the cell fills cover on their own, so the world shows through both at the same opacity. */
	static void FillRectAround(UCanvas* Canvas, const FBox2D& Panel, const FBox2D& Hole, const FColor& Color)
	{
		FillRect(Canvas, Panel.Min, FVector2D(Panel.Max.X - Panel.Min.X, Hole.Min.Y - Panel.Min.Y), Color);
		FillRect(Canvas, FVector2D(Panel.Min.X, Hole.Max.Y), FVector2D(Panel.Max.X - Panel.Min.X, Panel.Max.Y - Hole.Max.Y), Color);
		FillRect(Canvas, FVector2D(Panel.Min.X, Hole.Min.Y), FVector2D(Hole.Min.X - Panel.Min.X, Hole.Max.Y - Hole.Min.Y), Color);
		FillRect(Canvas, FVector2D(Hole.Max.X, Hole.Min.Y), FVector2D(Panel.Max.X - Hole.Max.X, Hole.Max.Y - Hole.Min.Y), Color);
	}

	static void OutlineRect(UCanvas* Canvas, const FVector2D& Position, const FVector2D& Size, const FColor& Color, float Thickness)
	{
		FCanvasBoxItem Item(Position, Size);
		Item.SetColor(FLinearColor(Color));
		Item.LineThickness = Thickness;
		Canvas->DrawItem(Item);
	}

	static void DrawLine(UCanvas* Canvas, const FVector2D& From, const FVector2D& To, const FColor& Color, float Thickness)
	{
		FCanvasLineItem Item(From, To);
		Item.SetColor(FLinearColor(Color));
		Item.LineThickness = Thickness;
		Canvas->DrawItem(Item);
	}

	/** Segments with an end outside Clip are skipped, since canvas items have no scissor. The segment count follows the radius in pixels,
	 *  so the hundreds of small circles a whole-map window can hold cost a few lines each; below MinCircleRadius the circle is a dot. */
	static void DrawCircle(UCanvas* Canvas, const FVector2D& Center, float Radius, const FColor& Color, float Thickness, const FBox2D& Clip)
	{
		if (Radius < MinCircleRadius)
		{
			if (Clip.IsInside(Center))
			{
				FillRect(Canvas, Center - FVector2D(Thickness, Thickness), FVector2D(Thickness * 2.f, Thickness * 2.f), Color);
			}

			return;
		}

		const int32 NumSegments = FMath::Clamp(FMath::CeilToInt32(Radius / PixelsPerCircleSegment), MinCircleSegments, MaxCircleSegments);
		FVector2D Previous = Center + FVector2D(Radius, 0.f);
		for (int32 Segment = 1; Segment <= NumSegments; ++Segment)
		{
			const float Angle = 2.f * UE_PI * Segment / NumSegments;
			const FVector2D Next = Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
			if (Clip.IsInside(Previous) && Clip.IsInside(Next))
			{
				DrawLine(Canvas, Previous, Next, Color, Thickness);
			}

			Previous = Next;
		}
	}

	static void FillTriangle(UCanvas* Canvas, const FVector2D& A, const FVector2D& B, const FVector2D& C, const FColor& Color)
	{
		FCanvasTriangleItem Item(A, B, C, GWhiteTexture);
		Item.SetColor(FLinearColor(Color));
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	}

	/** The rings, core, outline and corner of one cell, drawn over its fill; the legend draws each on a 12 px swatch. */
	static void DrawCellGlyphs(UCanvas* Canvas, const FBox2D& Rect, ENavMeshTileDebugOverviewFlags Flags, bool bHasBuildStates, float Pulse)
	{
		const FVector2D Size = Rect.GetSize();
		const float Side = Size.X;

		const bool bBuiltWithoutLayers = EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Built)
			&& !EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::HasLayers | ENavMeshTileDebugOverviewFlags::OutOfExtent);
		if (bHasBuildStates && bBuiltWithoutLayers && Side >= MinSideForOutlineGlyphs)
		{
			const FColor OutlineColor = EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Active) ? ActiveColor : BuiltColor;
			OutlineRect(Canvas, Rect.Min + FVector2D(0.5f, 0.5f), Size - FVector2D(1.f, 1.f), OutlineColor, 1.f);
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::DeferredDirty) && Side >= MinSideForDeferredCorner)
		{
			const FVector2D Corner(Rect.Max.X, Rect.Min.Y);
			FillTriangle(Canvas, Corner, Corner + FVector2D(0.f, Size.Y * 0.5f), Corner - FVector2D(Size.X * 0.5f, 0.f), InFlightColor);
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Pending | ENavMeshTileDebugOverviewFlags::Running))
		{
			const bool bThickRing = Side >= MinSideForOutlineGlyphs;
			const float Thickness = bThickRing ? 2.f : 1.25f;
			const float Inset = Thickness * 0.5f + (bThickRing ? 1.f : 0.f);
			OutlineRect(Canvas, Rect.Min + FVector2D(Inset, Inset), Size - FVector2D(2.f * Inset, 2.f * Inset), InFlightColor, Thickness);
			if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Running))
			{
				const float CoreSize = Side * (0.28f + 0.22f * Pulse);
				FillRect(Canvas, Rect.Min + (Size - FVector2D(CoreSize, CoreSize)) * 0.5f, FVector2D(CoreSize, CoreSize), InFlightColor);
			}
		}
	}

	static FColor SignificanceShade(uint8 Significance, uint8 MaxSignificance)
	{
		const int32 Band = FMath::Clamp(Significance * NumSignificanceBands / (MaxSignificance + 1), 0, NumSignificanceBands - 1);
		const uint8 Gray = static_cast<uint8>(0x22 + Band * (0x5c - 0x22) / (NumSignificanceBands - 1));
		return FColor(Gray, Gray, static_cast<uint8>(Gray + 8));
	}

	const TCHAR* CoverageTickResultText(ENavMeshCoverageTickResult Result)
	{
		switch (Result)
		{
		case ENavMeshCoverageTickResult::Inactive:
			return TEXT("inactive");
		case ENavMeshCoverageTickResult::ProgressiveBuildOff:
			return TEXT("progressive build off");
		case ENavMeshCoverageTickResult::NotGameWorld:
			return TEXT("not a game world");
		case ENavMeshCoverageTickResult::NoDetourMesh:
			return TEXT("no Detour mesh");
		case ENavMeshCoverageTickResult::NoSignificanceField:
			return TEXT("no significance field");
		case ENavMeshCoverageTickResult::BacklogFull:
			return TEXT("backlog full");
		case ENavMeshCoverageTickResult::NoInjectionBudget:
			return TEXT("no injection budget");
		case ENavMeshCoverageTickResult::StoppedAtComparison:
			return TEXT("stopped at comparison");
		case ENavMeshCoverageTickResult::Injected:
			return TEXT("injecting");
		case ENavMeshCoverageTickResult::NothingToInject:
			return TEXT("nothing to inject");
		default:
			break;
		}

		return TEXT("unknown");
	}

	static FString TileDebugOverviewFlagsText(ENavMeshTileDebugOverviewFlags Flags, bool bHasBuildStates)
	{
		TArray<FString> Words;
		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::OutOfExtent))
		{
			Words.Add(TEXT("outside tile grid"));
		}

		if (IsBuiltCell(Flags, bHasBuildStates))
		{
			Words.Add(TEXT("built"));
		}
		else if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Built))
		{
			Words.Add(TEXT("processed, no layers"));
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Active))
		{
			Words.Add(TEXT("active"));
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Held))
		{
			Words.Add(TEXT("held"));
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Pending))
		{
			Words.Add(TEXT("pending"));
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Running))
		{
			Words.Add(TEXT("running"));
		}

		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::DeferredDirty))
		{
			Words.Add(TEXT("deferred dirty"));
		}

		if (Words.IsEmpty())
		{
			Words.Add(TEXT("not built"));
		}

		return FString::Join(Words, TEXT(", "));
	}

#if WITH_RECAST
	/** Folds Overview, gathered over Cells.Window, into one byte per cell by FCellGrid's rule: OR of the flags, OutOfExtent only when
	 *  every tile in the cell is, and the highest significance. */
	static void BinOverview(const FNavMeshTileDebugOverview& Overview, const FCellGrid& Cells, TArray<uint8>& OutFlags
		, TArray<uint8>& OutSignificance)
	{
		constexpr uint8 OutOfExtentBit = static_cast<uint8>(ENavMeshTileDebugOverviewFlags::OutOfExtent);
		const bool bHasSignificance = Overview.Significance.Num() == Overview.Flags.Num();
		const int32 NumCells = Cells.NumCells();
		OutFlags.Init(0, NumCells);
		OutSignificance.Init(0, bHasSignificance ? NumCells : 0);
		TArray<uint8> AllTilesFlags;
		AllTilesFlags.Init(OutOfExtentBit, NumCells);

		for (int32 Index = 0; Index < Overview.Flags.Num(); ++Index)
		{
			const int32 Cell = Cells.CellIndexOfTile(Index);
			OutFlags[Cell] |= Overview.Flags[Index];
			AllTilesFlags[Cell] &= Overview.Flags[Index];
			if (bHasSignificance)
			{
				OutSignificance[Cell] = FMath::Max(OutSignificance[Cell], Overview.Significance[Index]);
			}
		}

		for (int32 Cell = 0; Cell < NumCells; ++Cell)
		{
			OutFlags[Cell] = static_cast<uint8>((OutFlags[Cell] & ~OutOfExtentBit) | (AllTilesFlags[Cell] & OutOfExtentBit));
		}
	}

	/** The tile rectangle the navmesh covers: the tile state grid extent when it has one, else the tile rectangle of the nav bounds,
	 *  which is empty when neither exists. */
	static FNavMeshTileGridExtent GetMapTileExtent(const ARecastNavMesh& NavMesh)
	{
		const FNavMeshTileGridExtent& GridExtent = NavMesh.GetTileGridExtent();
		return GridExtent.Num() > 0 ? GridExtent : NavMesh.GetNavBoundsTileExtent();
	}
#endif // WITH_RECAST

	/** TilesPerCell, CellsPerSide and the window size for a square of RequestedSideInTiles; the caller places Window.Origin. */
	static FCellGrid MakeUnplacedGrid(int32 RequestedSideInTiles)
	{
		const int32 SideInTiles = FMath::Clamp(RequestedSideInTiles, 1, MaxWindowSideInTiles);
		FCellGrid Grid;
		Grid.TilesPerCell = FMath::DivideAndRoundUp(SideInTiles, MaxCellsPerSide);
		Grid.CellsPerSide = FMath::Min(FMath::DivideAndRoundUp(SideInTiles, Grid.TilesPerCell), MaxWindowSideInTiles / Grid.TilesPerCell);
		Grid.Window.Width = Grid.CellsPerSide * Grid.TilesPerCell;
		Grid.Window.Height = Grid.Window.Width;
		return Grid;
	}

	/** Value rounded down to a multiple of Step, for negative values too; FMath::DivideAndRoundDown truncates toward zero instead. */
	static int32 FloorToMultiple(int32 Value, int32 Step)
	{
		return Value - ((Value % Step) + Step) % Step;
	}

	static FIntPoint FloorToMultiple(const FIntPoint& Value, int32 Step)
	{
		return FIntPoint(FloorToMultiple(Value.X, Step), FloorToMultiple(Value.Y, Step));
	}

	/** True when the bytes left in Ar can hold Count elements of BytesPerElement; a count they cannot hold is corrupt and fails the archive.
	 *  An archive without a known size (TotalSize INDEX_NONE) only has its sign checked. */
	static bool CanReadCount(FArchive& Ar, int32 Count, int32 BytesPerElement)
	{
		const int64 BytesLeft = Ar.TotalSize() >= 0 ? Ar.TotalSize() - Ar.Tell() : MAX_int64;
		if (Count >= 0 && Count <= BytesLeft / BytesPerElement)
		{
			return true;
		}

		Ar.SetError();
		return false;
	}
} // namespace UE::AdaptiveNavigation::Private

//----------------------------------------------------------------------//
// FCellGrid
//----------------------------------------------------------------------//

FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::MakeCentered(
	int32 RequestedSideInTiles, const FIntPoint& CenterTile, const FIntPoint& LatticeOrigin)
{
	using namespace UE::AdaptiveNavigation::Private;

	FCellGrid Grid = MakeUnplacedGrid(RequestedSideInTiles);
	// The window origin snaps to the cell lattice through LatticeOrigin, so a tile keeps its cell from one collect to the next and packs
	// compare cell for cell.
	const FIntPoint Centered = CenterTile - FIntPoint(Grid.Window.Width / 2, Grid.Window.Height / 2);
	Grid.Window.Origin = LatticeOrigin + FloorToMultiple(Centered - LatticeOrigin, Grid.TilesPerCell);
	return Grid;
}

FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::MakeCovering(
	const FNavMeshTileGridExtent& Extent)
{
	using namespace UE::AdaptiveNavigation::Private;

	FCellGrid Grid = MakeUnplacedGrid(FMath::Max(Extent.Width, Extent.Height));
	// Half the slack on each axis centers the extent, rounded down to whole cells so the origin stays on Extent.Origin's lattice, the
	// lattice origin MakeCentered uses, and the far edge stays covered. A capped window has no slack and crops the far edge.
	const FIntPoint Slack(Grid.Window.Width - Extent.Width, Grid.Window.Height - Extent.Height);
	Grid.Window.Origin = Extent.Origin - FloorToMultiple(Slack.ComponentMax(FIntPoint::ZeroValue) / 2, Grid.TilesPerCell);
	return Grid;
}

bool FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::SharesLattice(const FCellGrid& Other) const
{
	return TilesPerCell == Other.TilesPerCell && (Window.Origin.X - Other.Window.Origin.X) % TilesPerCell == 0
		&& (Window.Origin.Y - Other.Window.Origin.Y) % TilesPerCell == 0;
}

void FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::Serialize(FArchive& Ar)
{
	Ar << Window.Origin;
	Ar << Window.Width;
	Ar << Window.Height;
	Ar << CellsPerSide;
	Ar << TilesPerCell;
}

int32 FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::NumCells() const
{
	return CellsPerSide * CellsPerSide;
}

bool FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::IsConsistent() const
{
	return CellsPerSide > 0 && TilesPerCell > 0 && Window.Width == Window.Height && Window.Width == CellsPerSide * TilesPerCell;
}

int32 FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::CellIndexOfTile(int32 TileIndex) const
{
	return (TileIndex / Window.Width / TilesPerCell) * CellsPerSide + (TileIndex % Window.Width) / TilesPerCell;
}

FIntPoint FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::LocalTileOriginOfCell(int32 CellIndex) const
{
	return FIntPoint(CellIndex % CellsPerSide, CellIndex / CellsPerSide) * TilesPerCell;
}

FIntPoint FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::FirstTileOfCell(int32 CellIndex) const
{
	return Window.Origin + LocalTileOriginOfCell(CellIndex);
}

int32 FGameplayDebuggerCategory_AdaptiveNavigation::FCellGrid::CellIndexOfTile(const FIntPoint& Tile) const
{
	const int32 TileIndex = Window.ToIndex(Tile);
	return TileIndex == INDEX_NONE ? INDEX_NONE : CellIndexOfTile(TileIndex);
}

//----------------------------------------------------------------------//
// FRepData
//----------------------------------------------------------------------//

int32 FGameplayDebuggerCategory_AdaptiveNavigation::FRepData::ToMarkerUnits(double TileUnits)
{
	return static_cast<int32>(FMath::Clamp<int64>(FMath::RoundToInt64(TileUnits * MarkerUnitsPerTile), MIN_int32, MAX_int32));
}

double FGameplayDebuggerCategory_AdaptiveNavigation::FRepData::FromMarkerUnits(int32 Units)
{
	return static_cast<double>(Units) / MarkerUnitsPerTile;
}

void FGameplayDebuggerCategory_AdaptiveNavigation::FRepData::Serialize(FArchive& Ar)
{
	using namespace UE::AdaptiveNavigation::Private;

	// The bytes each marker loop below writes; a loaded count is checked against them so a corrupt pack cannot size the arrays.
	constexpr int32 InvokerWireBytes = sizeof(int32) * 2 + sizeof(uint16) + sizeof(uint8);
	constexpr int32 AgentWireBytes = sizeof(int32) * 2;

	Ar << NavDataName;
	Cells.Serialize(Ar);
	Ar << GridExtent.Origin;
	Ar << GridExtent.Width;
	Ar << GridExtent.Height;
	Ar << TileSizeUU;
	Ar << ReferenceTile;
	Ar << ReferenceOffsetX;
	Ar << ReferenceOffsetY;
	Ar << PlayerOffsetX;
	Ar << PlayerOffsetY;
	Ar << PlayerYawDegrees;
	Ar << ReferenceTileFlags;
	Ar << ReferenceTileSignificance;
	Ar << ReferenceTileLayerCount;
	Ar << MaxSignificance;
	Ar << CellFlags;
	Ar << CellSignificance;

	int32 NumInvokers = Invokers.Num();
	Ar << NumInvokers;
	if (Ar.IsLoading())
	{
		Invokers.SetNum(CanReadCount(Ar, NumInvokers, InvokerWireBytes) ? NumInvokers : 0);
	}

	for (FInvokerMarker& Marker : Invokers)
	{
		Ar << Marker.OffsetX;
		Ar << Marker.OffsetY;
		Ar << Marker.GenerationRadius;
		Ar << Marker.Priority;
	}

	int32 NumAgents = Agents.Num();
	Ar << NumAgents;
	if (Ar.IsLoading())
	{
		Agents.SetNum(CanReadCount(Ar, NumAgents, AgentWireBytes) ? NumAgents : 0);
	}

	for (FAgentMarker& Marker : Agents)
	{
		Ar << Marker.OffsetX;
		Ar << Marker.OffsetY;
	}

	Ar << AgentCountBeforeCap;
	Ar << BuiltCount;
	Ar << NotBuiltCount;
	Ar << PendingCount;
	Ar << BuildingCount;
	Ar << ActiveCount;
	Ar << PassiveCount;
	Ar << DeferredDirtyCount;
	Ar << ReleasesLastRefreshInterval;
	Ar << PoolHeadroomInSlots;
	Ar << SlotsPerBuild;
	Ar << UsedSlots;
	Ar << SlotCapacity;
	Ar << LastCoverageTickResult;

	uint8 Flags = static_cast<uint8>(((bHasBuildStates ? 1 : 0) << 0)
		| ((bHasAdaptiveStats ? 1 : 0) << 1)
		| ((bHasPoolStats ? 1 : 0) << 2)
		| ((bReferenceLocked ? 1 : 0) << 3));
	Ar << Flags;
	bHasBuildStates = (Flags & (1 << 0)) != 0;
	bHasAdaptiveStats = (Flags & (1 << 1)) != 0;
	bHasPoolStats = (Flags & (1 << 2)) != 0;
	bReferenceLocked = (Flags & (1 << 3)) != 0;
}

//----------------------------------------------------------------------//
// FGameplayDebuggerCategory_AdaptiveNavigation
//----------------------------------------------------------------------//

FGameplayDebuggerCategory_AdaptiveNavigation::FGameplayDebuggerCategory_AdaptiveNavigation()
	: ZoomStepIndex(UE::AdaptiveNavigation::Private::NearestZoomStepIndex(UE::AdaptiveNavigation::Private::WindowSizeInTiles))
{
	using ThisClass = FGameplayDebuggerCategory_AdaptiveNavigation;

	bShowOnlyWithDebugActor = false;
	bShowDataPackReplication = true;
	CollectDataInterval = UE::AdaptiveNavigation::Private::RefreshInterval;
	SetDataPackReplication<FRepData>(&DataPack);

	// Ctrl, not Shift: with Num Lock on, Windows turns Shift + a numpad digit into the navigation key (NumPad9 becomes PageUp), so the
	// chord never reaches the engine. Shift + Add, Subtract and Multiply belong to the Navmesh category and Ctrl + Add and Subtract to
	// EQS, both often on at the same time.
	const FGameplayDebuggerInputHandlerConfig ZoomInConfig(TEXT("Zoom In"), TEXT("NumPadNine"), FGameplayDebuggerInputModifier::Ctrl);
	const FGameplayDebuggerInputHandlerConfig ZoomOutConfig(TEXT("Zoom Out"), TEXT("NumPadSeven"), FGameplayDebuggerInputModifier::Ctrl);
	const FGameplayDebuggerInputHandlerConfig LockReferenceConfig(TEXT("Lock Reference"), TEXT("Divide"), FGameplayDebuggerInputModifier::Ctrl);

	ZoomInHandlerId = BindKeyPress(ZoomInConfig, this, &ThisClass::ZoomIn, EGameplayDebuggerInputMode::Replicated);
	ZoomOutHandlerId = BindKeyPress(ZoomOutConfig, this, &ThisClass::ZoomOut, EGameplayDebuggerInputMode::Replicated);
	LockReferenceHandlerId = BindKeyPress(LockReferenceConfig, this, &ThisClass::ToggleLockedReferenceLocation
		, EGameplayDebuggerInputMode::Replicated);
}

TSharedRef<FGameplayDebuggerCategory> FGameplayDebuggerCategory_AdaptiveNavigation::MakeInstance()
{
	return MakeShareable(new FGameplayDebuggerCategory_AdaptiveNavigation());
}

void FGameplayDebuggerCategory_AdaptiveNavigation::ZoomIn()
{
	using namespace UE::AdaptiveNavigation::Private;

	if (ZoomStepIndex == 0)
	{
		return;
	}

	// From the whole map, back to the largest fixed step that is narrower than it.
	ZoomStepIndex = ZoomStepIndex == WholeMapZoomStep ? LargestZoomStepBelow(MapSideInTiles) : ZoomStepIndex - 1;
	ForceImmediateCollect();
}

void FGameplayDebuggerCategory_AdaptiveNavigation::ZoomOut()
{
	using namespace UE::AdaptiveNavigation::Private;

	if (ZoomStepIndex == WholeMapZoomStep)
	{
		return;
	}

	// A fixed step that already covers the map is the whole map; MapSideInTiles is 0 until the first collect, so only fixed steps then.
	++ZoomStepIndex;
	if (ZoomStepIndex == WholeMapZoomStep || (MapSideInTiles > 0 && ZoomStepsInTiles[ZoomStepIndex] >= MapSideInTiles))
	{
		ZoomStepIndex = WholeMapZoomStep;
	}

	ForceImmediateCollect();
}

void FGameplayDebuggerCategory_AdaptiveNavigation::ToggleLockedReferenceLocation()
{
	bToggleLockedReferenceLocation = true;
	ForceImmediateCollect();
}

void FGameplayDebuggerCategory_AdaptiveNavigation::CollectData(APlayerController* OwnerPC, AActor* DebugActor)
{
	using namespace UE::AdaptiveNavigation::Private;

	// Built from scratch each collect, so every field an exit below leaves alone reads its default on the client; the name says
	// "none" until a Recast navmesh is found.
	FRepData Pack;
	Pack.NavDataName = TEXT("none");
	ON_SCOPE_EXIT
	{
		DataPack = MoveTemp(Pack);
	};

	UWorld* World = OwnerPC ? OwnerPC->GetWorld() : nullptr;
	UNavigationSystemV1* NavSys = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	if (NavSys == nullptr)
	{
		return;
	}

	// The player: the pawn or spectator, else the view point. The debugger's debug actor is not used: in a crowd it is whichever pawn
	// the debugger picked, and the panel should follow the player.
	const APawn* PlayerPawn = OwnerPC->GetPawnOrSpectator();

	FVector PlayerLocation = FVector::ZeroVector;
	float PlayerYawDegrees = 0.f;
	if (PlayerPawn)
	{
		PlayerLocation = PlayerPawn->GetActorLocation();

		// A pawn heads where it looks, its controller's rotation, which for the player is the camera; a character's actor yaw only turns
		// while it moves.
		PlayerYawDegrees = static_cast<float>(PlayerPawn->GetViewRotation().Yaw);
	}
	else
	{
		FVector ViewDirection;
		if (!GetViewPoint(OwnerPC, PlayerLocation, ViewDirection))
		{
			return;
		}

		PlayerYawDegrees = static_cast<float>(ViewDirection.Rotation().Yaw);
	}

	if (bToggleLockedReferenceLocation)
	{
		LockedReferenceLocation = LockedReferenceLocation.IsSet() ? TOptional<FVector>() : TOptional<FVector>(PlayerLocation);
		bToggleLockedReferenceLocation = false;
	}

	// The reference centers the window and picks the navmesh: the locked location while the lock is on, else the player.
	const FVector ReferenceLocation = LockedReferenceLocation.Get(PlayerLocation);
	Pack.bReferenceLocked = LockedReferenceLocation.IsSet();
	Pack.PlayerYawDegrees = PlayerYawDegrees;

	// The player pawn's own navmesh, else the default one.
	ANavigationData* NavData = PlayerPawn ? NavSys->GetNavDataForProps(PlayerPawn->GetNavAgentPropertiesRef(), ReferenceLocation) : nullptr;
	if (NavData == nullptr)
	{
		NavData = NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
	}

	const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavData);
	if (NavMesh == nullptr)
	{
		return;
	}

	Pack.NavDataName = NavMesh->GetName();

#if WITH_RECAST
	FVector2D ReferenceTileSpace;
	if (!NavMesh->WorldToNavMeshTileSpace(ReferenceLocation, ReferenceTileSpace))
	{
		return;
	}

	// The window is a fixed step centered on the reference, or the whole map; both sit on the cell lattice through the map's origin.
	const FNavMeshTileGridExtent MapExtent = GetMapTileExtent(*NavMesh);
	MapSideInTiles = FMath::Max(MapExtent.Width, MapExtent.Height);
	const bool bWholeMap = ZoomStepIndex == WholeMapZoomStep && MapSideInTiles > 0;
	const FIntPoint ReferenceTile(FMath::FloorToInt32(ReferenceTileSpace.X), FMath::FloorToInt32(ReferenceTileSpace.Y));
	const FCellGrid Cells = bWholeMap
		? FCellGrid::MakeCovering(MapExtent)
		: FCellGrid::MakeCentered(ZoomStepsInTiles[FMath::Min(ZoomStepIndex, WholeMapZoomStep - 1)], ReferenceTile, MapExtent.Origin);
	const FNavMeshTileGridExtent& Window = Cells.Window;

	// The gather costs the window's area. The interval grows with the side only, which keeps the whole 8 x 8 km map (820 tiles across)
	// near 0.9 s; a per-area rule would put it past 3 s.
	CollectDataInterval = RefreshInterval * FMath::Max(1.f, static_cast<float>(Window.Width) / MaxCellsPerSide);

	FNavMeshTileDebugOverview Overview;
	NavMesh->GatherTileDebugOverview(Window, Overview);

	Pack.Cells = Cells;
	Pack.GridExtent = NavMesh->GetTileGridExtent();
	Pack.TileSizeUU = NavMesh->GetTileSizeUU();
	Pack.bHasBuildStates = Overview.bHasBuildStates;
	Pack.MaxSignificance = Overview.MaxSignificance;
	if (Cells.TilesPerCell == 1)
	{
		Pack.CellFlags = MoveTemp(Overview.Flags);
		Pack.CellSignificance = MoveTemp(Overview.Significance);
	}
	else
	{
		BinOverview(Overview, Cells, Pack.CellFlags, Pack.CellSignificance);
	}

	// The reference tile is read on its own, so its line stays exact when the cells are coarser than tiles.
	FNavMeshTileDebugOverview ReferenceOverview;
	NavMesh->GatherTileDebugOverview(FNavMeshTileGridExtent{ ReferenceTile, 1, 1 }, ReferenceOverview);
	Pack.ReferenceTile = ReferenceTile;
	Pack.ReferenceTileFlags = ReferenceOverview.Flags[0];
	Pack.ReferenceTileSignificance = ReferenceOverview.Significance.Num() > 0 ? ReferenceOverview.Significance[0] : 0;
	Pack.ReferenceOffsetX = FRepData::ToMarkerUnits(ReferenceTileSpace.X - Window.Origin.X);
	Pack.ReferenceOffsetY = FRepData::ToMarkerUnits(ReferenceTileSpace.Y - Window.Origin.Y);

	// The player's marker sits at the reference unless the lock holds the window elsewhere.
	FVector2D PlayerTileSpace = ReferenceTileSpace;
	NavMesh->WorldToNavMeshTileSpace(PlayerLocation, PlayerTileSpace);
	Pack.PlayerOffsetX = FRepData::ToMarkerUnits(PlayerTileSpace.X - Window.Origin.X);
	Pack.PlayerOffsetY = FRepData::ToMarkerUnits(PlayerTileSpace.Y - Window.Origin.Y);

	TArray<FNavTileRef> ReferenceTileLayers;
	NavMesh->GetNavMeshTilesAt(ReferenceTile.X, ReferenceTile.Y, ReferenceTileLayers);
	Pack.ReferenceTileLayerCount = static_cast<uint8>(FMath::Min<int32>(ReferenceTileLayers.Num(), TNumericLimits<uint8>::Max()));

	CollectInvokerMarkers(NavSys, NavMesh, Window, Pack);
	CollectAgentMarkers(World, NavSys, NavMesh, Window, ReferenceTileSpace, Pack);

	FAdaptiveNavMeshBuildStats AdaptiveStats;
	if (NavMesh->GetAdaptiveBuildStats(AdaptiveStats))
	{
		CopyAdaptiveStats(AdaptiveStats, Pack);
	}

	// Both are O(1) reads of the Detour pool; GetMemoryStats walks every slot and is not worth it at this rate.
	Pack.SlotCapacity = NavMesh->GetNavMeshTilesCount();
	Pack.UsedSlots = NavMesh->GetNumActiveTiles();
	Pack.bHasPoolStats = Pack.SlotCapacity > 0;
#endif // WITH_RECAST
}

void FGameplayDebuggerCategory_AdaptiveNavigation::CollectInvokerMarkers(const UNavigationSystemV1* NavSys, const ARecastNavMesh* NavMesh
	, const FNavMeshTileGridExtent& Window, FRepData& OutPack)
{
#if WITH_RECAST
	// The cached invoker list is the one UpdateActiveTiles consumed, filtered to this navmesh's agent the way UpdateActiveTiles filters it
	// (Contains rejects INDEX_NONE as well), so circles and Active cells agree. Circles that reach into the window count.
	const int32 AgentIndex = NavSys->GetSupportedAgentIndex(NavMesh);
	const FBox2D WindowTileBounds(FVector2D(Window.Origin), FVector2D(Window.Origin + FIntPoint(Window.Width, Window.Height)));
	for (const FNavigationInvokerRaw& Invoker : NavSys->GetInvokerLocations())
	{
		if (!Invoker.SupportedAgents.Contains(AgentIndex))
		{
			continue;
		}

		FVector2D InvokerTileSpace;
		if (!NavMesh->WorldToNavMeshTileSpace(Invoker.Location, InvokerTileSpace))
		{
			continue;
		}

		const double RadiusInTiles = Invoker.RadiusMin / OutPack.TileSizeUU;
		if (!WindowTileBounds.ExpandBy(RadiusInTiles).IsInside(InvokerTileSpace))
		{
			continue;
		}

		FRepData::FInvokerMarker& Marker = OutPack.Invokers.AddDefaulted_GetRef();
		Marker.OffsetX = FRepData::ToMarkerUnits(InvokerTileSpace.X - Window.Origin.X);
		Marker.OffsetY = FRepData::ToMarkerUnits(InvokerTileSpace.Y - Window.Origin.Y);
		Marker.GenerationRadius = static_cast<uint16>(
			FMath::Clamp<int64>(FMath::RoundToInt64(RadiusInTiles * FRepData::MarkerUnitsPerTile), 0, MAX_uint16));
		Marker.Priority = static_cast<uint8>(Invoker.Priority);
	}
#endif // WITH_RECAST
}

void FGameplayDebuggerCategory_AdaptiveNavigation::CopyAdaptiveStats(const FAdaptiveNavMeshBuildStats& Stats, FRepData& OutPack)
{
	OutPack.bHasAdaptiveStats = true;
	OutPack.BuiltCount = Stats.BuiltCount;
	OutPack.NotBuiltCount = Stats.NotBuiltCount;
	OutPack.PendingCount = Stats.PendingCount;
	OutPack.BuildingCount = Stats.BuildingCount;
	OutPack.ActiveCount = Stats.ActiveCount;
	OutPack.PassiveCount = Stats.PassiveCount;
	OutPack.DeferredDirtyCount = Stats.DeferredDirtyCount;
	OutPack.ReleasesLastRefreshInterval = Stats.ReleasesLastRefreshInterval;
	OutPack.PoolHeadroomInSlots = Stats.PoolHeadroomInSlots;
	OutPack.SlotsPerBuild = Stats.SlotsPerBuild;
	OutPack.LastCoverageTickResult = static_cast<uint8>(Stats.LastCoverageTickResult);
}

void FGameplayDebuggerCategory_AdaptiveNavigation::CollectAgentMarkers(const UWorld* World, const UNavigationSystemV1* NavSys
	, const ARecastNavMesh* NavMesh, const FNavMeshTileGridExtent& Window, const FVector2D& ReferenceTileSpace, FRepData& OutPack) const
{
#if WITH_RECAST
	using namespace UE::AdaptiveNavigation::Private;

	const FVector2D WindowMin(Window.Origin);
	const FVector2D WindowMax = WindowMin + FVector2D(Window.Width, Window.Height);
	const FBox2D WindowTileBounds(WindowMin, WindowMax);

	struct FCandidate
	{
		FVector2D TileSpace;
		double DistanceSquared;
	};
	TArray<FCandidate> Candidates;

	const auto AddCandidate = [&Candidates, NavMesh, &WindowTileBounds, &ReferenceTileSpace](const FVector& WorldLocation)
	{
		FVector2D TileSpace;
		if (NavMesh->WorldToNavMeshTileSpace(WorldLocation, TileSpace) && WindowTileBounds.IsInside(TileSpace))
		{
			Candidates.Add(FCandidate{ TileSpace, FVector2D::DistSquared(TileSpace, ReferenceTileSpace) });
		}
	};

	for (const APawn* Pawn : TActorRange<APawn>(World))
	{
		AddCandidate(Pawn->GetActorLocation());
	}

	FVector2D WorldCornerA;
	FVector2D WorldCornerB;
	if (NavMesh->NavMeshTileSpaceToWorld(WindowMin, WorldCornerA) && NavMesh->NavMeshTileSpaceToWorld(WindowMax, WorldCornerB))
	{
		const FVector2D WorldMin = FVector2D::Min(WorldCornerA, WorldCornerB);
		const FVector2D WorldMax = FVector2D::Max(WorldCornerA, WorldCornerB);
		const FBox WorldBounds(FVector(WorldMin, -HALF_WORLD_MAX), FVector(WorldMax, HALF_WORLD_MAX));

		TArray<FVector> Locations;
		OnGatherAgentLocations.Broadcast(World, WorldBounds, Locations);
		for (const FVector& Location : Locations)
		{
			AddCandidate(Location);
		}
	}

	OutPack.AgentCountBeforeCap = Candidates.Num();

	const int32 Cap = FMath::Max(MaxAgents, 0);
	if (Candidates.Num() > Cap)
	{
		Algo::Sort(Candidates, [](const FCandidate& A, const FCandidate& B)
		{
			return A.DistanceSquared < B.DistanceSquared;
		});
		Candidates.SetNum(Cap);
	}

	OutPack.Agents.Reserve(Candidates.Num());
	for (const FCandidate& Candidate : Candidates)
	{
		FRepData::FAgentMarker& Marker = OutPack.Agents.AddDefaulted_GetRef();
		Marker.OffsetX = FRepData::ToMarkerUnits(Candidate.TileSpace.X - Window.Origin.X);
		Marker.OffsetY = FRepData::ToMarkerUnits(Candidate.TileSpace.Y - Window.Origin.Y);
	}
#endif // WITH_RECAST
}

void FGameplayDebuggerCategory_AdaptiveNavigation::OnDataPackReplicated(int32 DataPackId)
{
	FGameplayDebuggerCategory::OnDataPackReplicated(DataPackId);
	UpdateLandedCells(FPlatformTime::Seconds());
}

void FGameplayDebuggerCategory_AdaptiveNavigation::UpdateLandedCells(double Now)
{
	using namespace UE::AdaptiveNavigation::Private;

	for (TMap<FIntPoint, double>::TIterator It(LandedCellTimes); It; ++It)
	{
		if (Now - It.Value() > LandingHighlightSeconds)
		{
			It.RemoveCurrent();
		}
	}

	// The built bit is decided with the pack that carried the flags, since what built means depends on that pack's bHasBuildStates.
	const FCellGrid& Cells = DataPack.Cells;
	const bool bHasCells = Cells.IsConsistent() && DataPack.CellFlags.Num() == Cells.NumCells();
	TBitArray<> BuiltCells;
	if (bHasCells)
	{
		BuiltCells.Init(false, Cells.NumCells());
		for (int32 Index = 0; Index < Cells.NumCells(); ++Index)
		{
			const ENavMeshTileDebugOverviewFlags Flags = static_cast<ENavMeshTileDebugOverviewFlags>(DataPack.CellFlags[Index]);
			BuiltCells[Index] = IsBuiltCell(Flags, DataPack.bHasBuildStates) && !EnumHasAnyFlags(Flags, InFlightFlags);
		}
	}

	const bool bComparable = LandingHighlight != 0 && bHasCells && PreviousCells.IsConsistent()
		&& PreviousBuiltCells.Num() == PreviousCells.NumCells() && Cells.SharesLattice(PreviousCells)
		&& DataPack.NavDataName == PreviousNavDataName;
	if (bComparable)
	{
		for (int32 Index = 0; Index < Cells.NumCells(); ++Index)
		{
			const FIntPoint FirstTile = Cells.FirstTileOfCell(Index);
			const int32 PreviousCell = PreviousCells.CellIndexOfTile(FirstTile);
			if (PreviousCell != INDEX_NONE && BuiltCells[Index] && !PreviousBuiltCells[PreviousCell])
			{
				LandedCellTimes.Add(FirstTile, Now);
			}
		}
	}

	PreviousCells = Cells;
	PreviousBuiltCells = MoveTemp(BuiltCells);
	PreviousNavDataName = DataPack.NavDataName;
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext)
{
	using namespace UE::AdaptiveNavigation::Private;

	CanvasContext.Printf(TEXT("[{yellow}%s{white}] [{yellow}%s{white}]: zoom   [{yellow}%s{white}]: %s")
		, *GetInputHandlerDescription(ZoomInHandlerId), *GetInputHandlerDescription(ZoomOutHandlerId)
		, *GetInputHandlerDescription(LockReferenceHandlerId), DataPack.bReferenceLocked ? TEXT("reference locked") : TEXT("lock reference"));

	UCanvas* Canvas = CanvasContext.Canvas.Get();
	const FNavMeshTileGridExtent& Window = DataPack.Cells.Window;
	if (Canvas == nullptr || !DataPack.Cells.IsConsistent() || DataPack.CellFlags.Num() != DataPack.Cells.NumCells())
	{
		CanvasContext.Printf(TEXT("Navigation data: {silver}%s"), *DataPack.NavDataName);
		return;
	}

	// Panel layout: the grid is square, the legend sits to its right, the pool bar and stats below.
	const float ChromeWidth = PanelPadding * 2.f + LegendGap + LegendWidth;
	const float ChromeHeight = PanelPadding * 2.f + TitleHeight + PoolBarBlockHeight + StatsBlockHeight;
	const float GridSize = FMath::FloorToFloat(FMath::Clamp(static_cast<float>(PanelSize), MinGridSize
		, FMath::Min(Canvas->ClipX - 2.f * PanelMargin - ChromeWidth, Canvas->ClipY - 2.f * PanelMargin - ChromeHeight)));
	const float PanelWidth = GridSize + ChromeWidth;
	const float PanelHeight = GridSize + ChromeHeight;

	// The panel sits in the bottom-right corner, on whole pixels.
	const FVector2D PanelPosition(FMath::RoundToFloat(Canvas->ClipX - PanelMargin - PanelWidth)
		, FMath::RoundToFloat(Canvas->ClipY - PanelMargin - PanelHeight));

	FGridLayout Layout;
	Layout.GridPosition = PanelPosition + FVector2D(PanelPadding, PanelPadding + TitleHeight);
	Layout.GridSize = GridSize;
	Layout.PixelsPerTile = GridSize / Window.Width;
	Layout.Cells = DataPack.Cells;
	const FBox2D GridBounds = Layout.Bounds();

	FillRectAround(Canvas, FBox2D(PanelPosition, PanelPosition + FVector2D(PanelWidth, PanelHeight)), GridBounds, WithOpacity(PanelColor));
	OutlineRect(Canvas, PanelPosition, FVector2D(PanelWidth, PanelHeight), BorderColor, 1.f);

	CanvasContext.PrintAt(PanelPosition.X + PanelPadding, PanelPosition.Y + PanelPadding, InkColor, TEXT("AdaptiveNavigation"));
	FString TitleStats = FString::Printf(TEXT("%s   %d x %d tiles   %.0f uu/tile   %.0f m across")
		, *DataPack.NavDataName, Window.Width, Window.Height, DataPack.TileSizeUU, Window.Width * DataPack.TileSizeUU / 100.f);
	if (DataPack.Cells.TilesPerCell > 1)
	{
		TitleStats += FString::Printf(TEXT("   %d x %d tiles per cell"), DataPack.Cells.TilesPerCell, DataPack.Cells.TilesPerCell);
	}

	CanvasContext.PrintAt(PanelPosition.X + PanelPadding + TitleStatsOffset, PanelPosition.Y + PanelPadding, MutedColor, TitleStats);

	const bool bHasSignificance = DataPack.CellSignificance.Num() == DataPack.CellFlags.Num();
	DrawCells(Canvas, Layout, bHasSignificance);
	DrawExtentBorder(Canvas, Layout);
	DrawMarkers(Canvas, Layout);
	DrawScaleBar(CanvasContext, Canvas, Layout);
	DrawLegend(CanvasContext, Canvas, FVector2D(GridBounds.Max.X + LegendGap, GridBounds.Min.Y), bHasSignificance);

	const float BarWidth = GridSize + LegendGap + LegendWidth;
	const float TextY = DrawPoolBar(CanvasContext, Canvas, FVector2D(GridBounds.Min.X, GridBounds.Max.Y + PoolBarTopGap), BarWidth);
	DrawStatsLines(CanvasContext, FVector2D(GridBounds.Min.X, TextY), bHasSignificance);
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawCells(UCanvas* Canvas, const UE::AdaptiveNavigation::Private::FGridLayout& Layout
	, bool bHasSignificance) const
{
	using namespace UE::AdaptiveNavigation::Private;

	const int32 CellsPerSide = Layout.Cells.CellsPerSide;

	// Cells: one tile item per run of equal color on each row; every cell is covered exactly once, so the opacity stays even.
	for (int32 Row = 0; Row < CellsPerSide; ++Row)
	{
		int32 RunStart = 0;
		FColor RunColor = CellFillColor(Layout.IndexAt(Row, 0), bHasSignificance);
		for (int32 Column = 1; Column <= CellsPerSide; ++Column)
		{
			const FColor Color = Column < CellsPerSide ? CellFillColor(Layout.IndexAt(Row, Column), bHasSignificance) : FColor::Transparent;
			if (Color != RunColor || Column == CellsPerSide)
			{
				const FVector2D RunSize(Layout.ColumnLeft(Column) - Layout.ColumnLeft(RunStart), Layout.RowTop(Row + 1) - Layout.RowTop(Row));
				FillRect(Canvas, FVector2D(Layout.ColumnLeft(RunStart), Layout.RowTop(Row)), RunSize, WithOpacity(RunColor));
				RunStart = Column;
				RunColor = Color;
			}
		}
	}

	// Landing highlight: a white edge that fades over LandingHighlightSeconds on the cells UpdateLandedCells saw turn built.
	if (LandingHighlight != 0 && !LandedCellTimes.IsEmpty())
	{
		const double Now = FPlatformTime::Seconds();
		for (const TPair<FIntPoint, double>& Landed : LandedCellTimes)
		{
			const float Age = static_cast<float>(Now - Landed.Value);
			const int32 Cell = Layout.Cells.CellIndexOfTile(Landed.Key);
			if (Age >= LandingHighlightSeconds || Cell == INDEX_NONE)
			{
				continue;
			}

			FColor EdgeColor = InkColor;
			EdgeColor.A = static_cast<uint8>(FMath::RoundToInt(255.f * (1.f - Age / LandingHighlightSeconds)));
			const FBox2D Rect = Layout.CellRect(Cell);
			if (Layout.CellSideInPixels() >= MinCellSideForLandingEdge)
			{
				OutlineRect(Canvas, Rect.Min + FVector2D(0.5f, 0.5f), Rect.GetSize() - FVector2D(1.f, 1.f), EdgeColor, 1.f);
			}
			else
			{
				FillRect(Canvas, Rect, EdgeColor);
			}
		}
	}

	// Glyphs are per cell, not run-merged: one box item per built-without-layers cell from 10 px per cell up (64 x 64 at the default
	// panel size) and two or three items per in-flight cell. Cells with no glyph skip the rect math; cells under 2 px skip them all.
	if (Layout.CellSideInPixels() < MinCellSideForGlyphs)
	{
		return;
	}

	const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>(FPlatformTime::Seconds()) * PulseRadiansPerSecond);
	constexpr ENavMeshTileDebugOverviewFlags GlyphFlags = InFlightFlags | ENavMeshTileDebugOverviewFlags::DeferredDirty;
	for (int32 Index = 0; Index < DataPack.CellFlags.Num(); ++Index)
	{
		const ENavMeshTileDebugOverviewFlags Flags = static_cast<ENavMeshTileDebugOverviewFlags>(DataPack.CellFlags[Index]);
		const bool bHasGlyph = EnumHasAnyFlags(Flags, GlyphFlags)
			|| (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Built) && !EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::HasLayers));
		if (bHasGlyph)
		{
			DrawCellGlyphs(Canvas, Layout.CellRect(Index), Flags, DataPack.bHasBuildStates, Pulse);
		}
	}
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawExtentBorder(UCanvas* Canvas, const UE::AdaptiveNavigation::Private::FGridLayout& Layout) const
{
	using namespace UE::AdaptiveNavigation::Private;

	// Only the edges that fall inside the grid, so a window inside the extent shows no border at all.
	if (!DataPack.bHasBuildStates || DataPack.GridExtent.Num() == 0)
	{
		return;
	}

	const FBox2D GridBounds = Layout.Bounds();
	const FIntPoint LocalMin = DataPack.GridExtent.Origin - Layout.Cells.Window.Origin;
	const FBox2D Extent = Layout.LocalRectToScreen(LocalMin, LocalMin + FIntPoint(DataPack.GridExtent.Width, DataPack.GridExtent.Height));
	const FBox2D Visible = Extent.Overlap(GridBounds);
	if (!Visible.bIsValid || Visible.GetArea() <= 0.f)
	{
		return;
	}

	const auto DrawEdge = [Canvas](const FVector2D& From, const FVector2D& To)
	{
		DrawLine(Canvas, From, To, ExtentBorderColor, 1.f);
	};
	if (Extent.Min.X > GridBounds.Min.X)
	{
		DrawEdge(FVector2D(Extent.Min.X + 0.5f, Visible.Min.Y), FVector2D(Extent.Min.X + 0.5f, Visible.Max.Y));
	}

	if (Extent.Max.X < GridBounds.Max.X)
	{
		DrawEdge(FVector2D(Extent.Max.X - 0.5f, Visible.Min.Y), FVector2D(Extent.Max.X - 0.5f, Visible.Max.Y));
	}

	if (Extent.Min.Y > GridBounds.Min.Y)
	{
		DrawEdge(FVector2D(Visible.Min.X, Extent.Min.Y + 0.5f), FVector2D(Visible.Max.X, Extent.Min.Y + 0.5f));
	}

	if (Extent.Max.Y < GridBounds.Max.Y)
	{
		DrawEdge(FVector2D(Visible.Min.X, Extent.Max.Y - 0.5f), FVector2D(Visible.Max.X, Extent.Max.Y - 0.5f));
	}
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawMarkers(UCanvas* Canvas, const UE::AdaptiveNavigation::Private::FGridLayout& Layout) const
{
	using namespace UE::AdaptiveNavigation::Private;

	const FBox2D GridBounds = Layout.Bounds();
	for (const FRepData::FInvokerMarker& Marker : DataPack.Invokers)
	{
		const float Radius = static_cast<float>(FRepData::FromMarkerUnits(Marker.GenerationRadius) * Layout.PixelsPerTile);
		DrawCircle(Canvas, Layout.OffsetToScreen(FRepData::FromMarkerUnits(Marker.OffsetX), FRepData::FromMarkerUnits(Marker.OffsetY))
			, Radius, InkColor, 1.f, GridBounds);
	}

	const float DotSize = FMath::Clamp(Layout.PixelsPerTile * AgentDotTileFraction, MinAgentDotSize, MaxAgentDotSize);
	for (const FRepData::FAgentMarker& Marker : DataPack.Agents)
	{
		const FVector2D Center = Layout.OffsetToScreen(FRepData::FromMarkerUnits(Marker.OffsetX), FRepData::FromMarkerUnits(Marker.OffsetY));
		if (!GridBounds.IsInside(Center))
		{
			continue;
		}

		FillRect(Canvas, Center - FVector2D(DotSize, DotSize) * 0.5f, FVector2D(DotSize, DotSize), InkColor);
	}

	// The lock point draws as a cross while the lock holds the window there.
	if (DataPack.bReferenceLocked)
	{
		const FVector2D LockCenter = Layout.OffsetToScreen(FRepData::FromMarkerUnits(DataPack.ReferenceOffsetX)
			, FRepData::FromMarkerUnits(DataPack.ReferenceOffsetY));
		const FVector2D Across(LockCrossHalfLength, 0.f);
		const FVector2D Down(0.f, LockCrossHalfLength);
		DrawLine(Canvas, LockCenter - Across, LockCenter + Across, InkColor, 2.f);
		DrawLine(Canvas, LockCenter - Down, LockCenter + Down, InkColor, 2.f);
	}

	const FVector2D MarkerSize(MarkerSquareSize, MarkerSquareSize);

	// The player's marker with a heading tick: yaw 0 is +X world, which points up on screen. It leaves the grid when the lock holds the
	// window elsewhere and the player walks out of it.
	const FVector2D Center = Layout.OffsetToScreen(FRepData::FromMarkerUnits(DataPack.PlayerOffsetX)
		, FRepData::FromMarkerUnits(DataPack.PlayerOffsetY));
	if (GridBounds.IsInside(Center))
	{
		const float YawRadians = FMath::DegreesToRadians(DataPack.PlayerYawDegrees);
		const FVector2D Heading(FMath::Sin(YawRadians), -FMath::Cos(YawRadians));
		DrawLine(Canvas, Center, Center + Heading * HeadingLength, InkColor, 2.f);
		FillRect(Canvas, Center - MarkerSize * 0.5f, MarkerSize, InkColor);
	}
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawScaleBar(FGameplayDebuggerCanvasContext& CanvasContext, UCanvas* Canvas
	, const UE::AdaptiveNavigation::Private::FGridLayout& Layout) const
{
	using namespace UE::AdaptiveNavigation::Private;

	int32 BarTiles = ScaleBarTileChoices[0];
	for (const int32 Choice : ScaleBarTileChoices)
	{
		if (Choice * Layout.PixelsPerTile <= Layout.GridSize * ScaleBarMaxFraction)
		{
			BarTiles = Choice;
		}
	}

	const float BarPixels = BarTiles * Layout.PixelsPerTile;
	const FVector2D BarEnd = Layout.Bounds().Max - FVector2D(ScaleBarMargin, ScaleBarMargin);
	FillRect(Canvas, BarEnd - FVector2D(BarPixels + ScaleBarBackdropPadding, ScaleBarLabelOffset)
		, FVector2D(BarPixels + 2.f * ScaleBarBackdropPadding, ScaleBarBackdropHeight), WithOpacity(ScaleBarBackdropColor));
	DrawLine(Canvas, BarEnd - FVector2D(BarPixels, 0.f), BarEnd, InkColor, 2.f);
	CanvasContext.PrintAt(BarEnd.X - BarPixels, BarEnd.Y - ScaleBarLabelOffset, InkColor
		, FString::Printf(TEXT("%d tiles = %.0f m"), BarTiles, BarTiles * DataPack.TileSizeUU / 100.f));
}

float FGameplayDebuggerCategory_AdaptiveNavigation::DrawPoolBar(FGameplayDebuggerCanvasContext& CanvasContext, UCanvas* Canvas
	, const FVector2D& Position, float BarWidth) const
{
	using namespace UE::AdaptiveNavigation::Private;

	float TextY = Position.Y;
	if (!DataPack.bHasPoolStats || DataPack.SlotCapacity <= 0)
	{
		return TextY;
	}

	// The bar shows used slots, then the slots the builds in flight will take (SlotsPerBuild each, the generator's claim), then free slots,
	// with the headroom band at the right end.
	const auto SlotsToPixels = [BarWidth, this](int32 Slots)
	{
		return FMath::RoundToFloat(BarWidth * Slots / DataPack.SlotCapacity);
	};
	FillRect(Canvas, FVector2D(Position.X, TextY), FVector2D(BarWidth, PoolBarHeight), WithOpacity(BarBackgroundColor));

	const float UsedPixels = SlotsToPixels(FMath::Min(DataPack.UsedSlots, DataPack.SlotCapacity));
	FillRect(Canvas, FVector2D(Position.X, TextY), FVector2D(UsedPixels, PoolBarHeight), WithOpacity(ActiveColor));

	const int32 InFlight = DataPack.PendingCount + DataPack.BuildingCount;
	const int32 InFlightSlots = InFlight * DataPack.SlotsPerBuild;
	const float InFlightPixels = SlotsToPixels(FMath::Min(DataPack.UsedSlots + InFlightSlots, DataPack.SlotCapacity)) - UsedPixels;
	FillRect(Canvas, FVector2D(Position.X + UsedPixels, TextY), FVector2D(InFlightPixels, PoolBarHeight), WithOpacity(InFlightColor));

	// The headroom band and the counts beside the bar come from the adaptive stats, so they draw only with them.
	FString CountsText;
	if (DataPack.bHasAdaptiveStats)
	{
		const float BarEndX = Position.X + BarWidth;
		const float HeadroomX = BarEndX - SlotsToPixels(DataPack.PoolHeadroomInSlots);
		for (float LineX = HeadroomX; LineX < BarEndX; LineX += HeadroomHatchStep)
		{
			const float LineEndX = FMath::Min(LineX + PoolBarHeight, BarEndX);
			DrawLine(Canvas, FVector2D(LineX, TextY + PoolBarHeight), FVector2D(LineEndX, TextY), BorderColor, 1.f);
		}

		DrawLine(Canvas, FVector2D(HeadroomX, TextY - 2.f), FVector2D(HeadroomX, TextY + PoolBarHeight + 2.f), Ink2Color, 1.f);
		CountsText = FString::Printf(TEXT("in flight %d (%d slots)   headroom %d   released %d per interval")
			, InFlight, InFlightSlots, DataPack.PoolHeadroomInSlots, DataPack.ReleasesLastRefreshInterval);
	}

	TextY += PoolBarHeight + 4.f;
	CanvasContext.PrintAt(Position.X, TextY, InkColor, FString::Printf(TEXT("Pool %d / %d slots"), DataPack.UsedSlots, DataPack.SlotCapacity));
	if (!CountsText.IsEmpty())
	{
		CanvasContext.PrintAt(Position.X + PoolCountsOffset, TextY, Ink2Color, CountsText);
	}

	return TextY + LegendRowHeight;
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawStatsLines(FGameplayDebuggerCanvasContext& CanvasContext, const FVector2D& Position
	, bool bHasSignificance) const
{
	using namespace UE::AdaptiveNavigation::Private;

	if (DataPack.bHasAdaptiveStats)
	{
		const FString AgentsText = DataPack.AgentCountBeforeCap > DataPack.Agents.Num()
			? FString::Printf(TEXT("   agents %d of %d"), DataPack.Agents.Num(), DataPack.AgentCountBeforeCap)
			: FString();
		CanvasContext.PrintAt(Position.X, Position.Y, Ink2Color
			, FString::Printf(TEXT("Built %d   NotBuilt %d   Pending %d   Running %d   Active %d   Passive %d   DeferredDirty %d   Coverage: %s%s")
				, DataPack.BuiltCount, DataPack.NotBuiltCount, DataPack.PendingCount, DataPack.BuildingCount, DataPack.ActiveCount
				, DataPack.PassiveCount, DataPack.DeferredDirtyCount
				, CoverageTickResultText(static_cast<ENavMeshCoverageTickResult>(DataPack.LastCoverageTickResult)), *AgentsText));
	}
	else
	{
		CanvasContext.PrintAt(Position.X, Position.Y, Ink2Color, DataPack.bHasBuildStates
			? TEXT("No adaptive build stats")
			: TEXT("No build states (progressive build off): fills follow the layers in the mesh"));
	}

	// The reference tile line comes from the server's own read of that tile.
	FString Description = TileDebugOverviewFlagsText(static_cast<ENavMeshTileDebugOverviewFlags>(DataPack.ReferenceTileFlags)
		, DataPack.bHasBuildStates);
	Description += FString::Printf(TEXT(", %d layer%s"), DataPack.ReferenceTileLayerCount
		, DataPack.ReferenceTileLayerCount == 1 ? TEXT("") : TEXT("s"));
	if (bHasSignificance)
	{
		Description += FString::Printf(TEXT(", significance %d"), DataPack.ReferenceTileSignificance);
	}

	CanvasContext.PrintAt(Position.X, Position.Y + LegendRowHeight, MutedColor, FString::Printf(TEXT("Reference tile (%d, %d): %s%s")
		, DataPack.ReferenceTile.X, DataPack.ReferenceTile.Y, *Description, DataPack.bReferenceLocked ? TEXT("   [locked]") : TEXT("")));
}

FColor FGameplayDebuggerCategory_AdaptiveNavigation::CellFillColor(int32 Index, bool bHasSignificance) const
{
	using namespace UE::AdaptiveNavigation::Private;

	const ENavMeshTileDebugOverviewFlags Flags = static_cast<ENavMeshTileDebugOverviewFlags>(DataPack.CellFlags[Index]);
	if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::OutOfExtent))
	{
		return OutsideColor;
	}

	if (IsBuiltCell(Flags, DataPack.bHasBuildStates))
	{
		if (EnumHasAnyFlags(Flags, ENavMeshTileDebugOverviewFlags::Active))
		{
			return ActiveColor;
		}

		return BuiltColor;
	}

	return bHasSignificance ? SignificanceShade(DataPack.CellSignificance[Index], DataPack.MaxSignificance) : NotBuiltColor;
}

void FGameplayDebuggerCategory_AdaptiveNavigation::DrawLegend(FGameplayDebuggerCanvasContext& CanvasContext, UCanvas* Canvas
	, const FVector2D& Position, bool bHasSignificance) const
{
	using namespace UE::AdaptiveNavigation::Private;

	// Each row is one cell look: a fill and the flags whose glyphs DrawCellGlyphs draws on a swatch. The fills and their order repeat
	// CellFillColor by hand, so a change there is a change here.
	struct FLegendRow
	{
		const TCHAR* Label;
		FColor Fill;
		ENavMeshTileDebugOverviewFlags SampleFlags;
	};
	const FLegendRow Rows[] =
	{
		{ TEXT("Built, active"), ActiveColor, ENavMeshTileDebugOverviewFlags::None },
		{ TEXT("Built"), BuiltColor, ENavMeshTileDebugOverviewFlags::None },
		{ TEXT("Not built"), NotBuiltColor, ENavMeshTileDebugOverviewFlags::None },
		{ TEXT("Built, no layers"), NotBuiltColor, ENavMeshTileDebugOverviewFlags::Built },	// Processed, nothing walkable, no pool slot.
		{ TEXT("Pending"), NotBuiltColor, ENavMeshTileDebugOverviewFlags::Pending },
		{ TEXT("Running"), NotBuiltColor, ENavMeshTileDebugOverviewFlags::Running },
		{ TEXT("Deferred dirty"), BuiltColor, ENavMeshTileDebugOverviewFlags::DeferredDirty },
		{ TEXT("Outside tile grid"), OutsideColor, ENavMeshTileDebugOverviewFlags::None },
	};

	float RowY = Position.Y;
	CanvasContext.PrintAt(Position.X, RowY, InkColor, TEXT("Legend"));
	RowY += LegendRowHeight;

	for (const FLegendRow& Row : Rows)
	{
		const FBox2D Swatch(FVector2D(Position.X, RowY + 2.f), FVector2D(Position.X + LegendSwatchSize, RowY + 2.f + LegendSwatchSize));
		FillRect(Canvas, Swatch, WithOpacity(Row.Fill));
		DrawCellGlyphs(Canvas, Swatch, Row.SampleFlags, bLegendShowsBuildStates, LegendSwatchPulse);
		CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color, Row.Label);
		RowY += LegendRowHeight;
	}

	if (LandingHighlight != 0)
	{
		const FBox2D Swatch(FVector2D(Position.X, RowY + 2.f), FVector2D(Position.X + LegendSwatchSize, RowY + 2.f + LegendSwatchSize));
		FillRect(Canvas, Swatch, WithOpacity(BuiltColor));
		OutlineRect(Canvas, Swatch.Min + FVector2D(0.5f, 0.5f), Swatch.GetSize() - FVector2D(1.f, 1.f), InkColor, 1.f);
		CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color
			, FString::Printf(TEXT("Landed in the last %.0f s"), LandingHighlightSeconds));
		RowY += LegendRowHeight;
	}

	if (bHasSignificance)
	{
		for (int32 Band = 0; Band < LegendSignificanceBands; ++Band)
		{
			FillRect(Canvas, FVector2D(Position.X + Band * LegendSignificanceBandWidth, RowY + 2.f)
				, FVector2D(LegendSignificanceBandWidth, LegendSwatchSize)
				, WithOpacity(SignificanceShade(static_cast<uint8>(Band * LegendSignificanceStep), LegendSignificanceMax)));
		}

		CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color, TEXT("shade: significance"));
		RowY += LegendRowHeight;
	}

	FillRect(Canvas, FVector2D(Position.X + 2.f, RowY + 4.f), FVector2D(LegendReferenceSwatchSize, LegendReferenceSwatchSize), InkColor);
	DrawLine(Canvas, FVector2D(Position.X + 6.f, RowY + 8.f), FVector2D(Position.X + 14.f, RowY), InkColor, 2.f);
	CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color, TEXT("Player + heading"));
	RowY += LegendRowHeight;

	if (DataPack.bReferenceLocked)
	{
		const FVector2D CrossCenter(Position.X + 6.f, RowY + 8.f);
		const FVector2D Across(LegendCrossHalfLength, 0.f);
		const FVector2D Down(0.f, LegendCrossHalfLength);
		DrawLine(Canvas, CrossCenter - Across, CrossCenter + Across, InkColor, 2.f);
		DrawLine(Canvas, CrossCenter - Down, CrossCenter + Down, InkColor, 2.f);
		CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color, TEXT("Locked reference"));
		RowY += LegendRowHeight;
	}

	FillRect(Canvas, FVector2D(Position.X + 4.5f, RowY + 6.5f), FVector2D(LegendAgentDotSize, LegendAgentDotSize), InkColor);
	CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color, TEXT("Agent"));
	RowY += LegendRowHeight;

	// An invoker is an agent dot inside its generation circle; the two come from different lists and coincide on screen.
	const FBox2D NoClip(FVector2D(-1.f, -1.f), FVector2D(Canvas->ClipX + 1.f, Canvas->ClipY + 1.f));
	FillRect(Canvas, FVector2D(Position.X + 4.5f, RowY + 6.5f), FVector2D(LegendAgentDotSize, LegendAgentDotSize), InkColor);
	DrawCircle(Canvas, FVector2D(Position.X + 6.f, RowY + 8.f), LegendCircleRadius, InkColor, 1.f, NoClip);
	CanvasContext.PrintAt(Position.X + LegendTextIndent, RowY, Ink2Color, TEXT("Invoker"));
}

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
