// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRewindRenderingComponent.h"
#include "ShowFlags/EditorShowFlags.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Algo/AnyOf.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Debug/DebugDrawService.h"
#include "DynamicMeshBuilder.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Internationalization/Text.h"
#include "NavAreas/NavArea.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPerfStats.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationRewindSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SceneView.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Navigation::Rewind
{
	static constexpr FColor PinnedFillColor(255, 255, 255, 64);
	static constexpr float HoveredPolygonThickness = 4.f;
	static constexpr float PinnedPolygonThickness = 7.f;
	static constexpr float HoveredLinkThickness = 8.f;
	static constexpr float PinnedLinkThickness = 12.f;
	/** Thinner than a hovered link, so the links of a pinned polygon do not read as hovered. */
	static constexpr float ConnectedLinkThickness = 2.f;

	// The editor's default ARecastNavMesh drawing.
	static constexpr int32 DetailFlags = (1 << static_cast<int32>(ENavMeshDetailFlags::FilledPolys))
		| (1 << static_cast<int32>(ENavMeshDetailFlags::BoundaryEdges))
		| (1 << static_cast<int32>(ENavMeshDetailFlags::NavLinks));

	struct FViewerWindowGeometry
	{
		FBox Bounds = FBox(ForceInit);
		int32 IntersectingTiles = 0;
		int32 ValidFittedBounds = 0;
	};

	static FViewerWindowGeometry GetViewerWindowGeometry(const FNavigationCursorMesh& Mesh,
		const TPair<FNavigationTileKey, FNavigationTileKey>& Window)
	{
		const int32 MinX = FMath::Min(Window.Key.X, Window.Value.X);
		const int32 MinY = FMath::Min(Window.Key.Y, Window.Value.Y);
		const int32 MaxX = FMath::Max(Window.Key.X, Window.Value.X);
		const int32 MaxY = FMath::Max(Window.Key.Y, Window.Value.Y);
		FViewerWindowGeometry Result;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
		{
			if (!Tile.Value.HasCurrentPolygons() || Tile.Key.X < MinX || Tile.Key.X > MaxX
				|| Tile.Key.Y < MinY || Tile.Key.Y > MaxY)
			{
				continue;
			}

			++Result.IntersectingTiles;
			const FBox& Fitted = Tile.Value.Polygons->FittedBounds;
			if (!Fitted.IsValid)
			{
				continue;
			}

			++Result.ValidFittedBounds;
			const FBox& Bounds = Tile.Value.Polygons->Bounds;
			if (Bounds.IsValid)
			{
				Result.Bounds += FBox(FVector(Bounds.Min.X, Bounds.Min.Y, Fitted.Min.Z),
					FVector(Bounds.Max.X, Bounds.Max.Y, Fitted.Max.Z));
			}
		}

		// Grid metadata supplies XY only; a window still needs recorded fitted height.
		if (Result.Bounds.IsValid && Mesh.TileGrid.IsSet() && Mesh.TileGrid->IsValid())
		{
			const FNavigationRecordedTileGrid& Grid = Mesh.TileGrid.GetValue();
			const double WorldMinX = -Grid.RecastOrigin.X - (static_cast<double>(MaxX) + 1.) * Grid.TileSize;
			const double WorldMinY = -Grid.RecastOrigin.Z - (static_cast<double>(MaxY) + 1.) * Grid.TileSize;
			const double WorldMaxX = -Grid.RecastOrigin.X - static_cast<double>(MinX) * Grid.TileSize;
			const double WorldMaxY = -Grid.RecastOrigin.Z - static_cast<double>(MinY) * Grid.TileSize;
			if (FMath::IsFinite(WorldMinX) && FMath::IsFinite(WorldMinY)
				&& FMath::IsFinite(WorldMaxX) && FMath::IsFinite(WorldMaxY))
			{
				Result.Bounds.Min.X = WorldMinX;
				Result.Bounds.Min.Y = WorldMinY;
				Result.Bounds.Max.X = WorldMaxX;
				Result.Bounds.Max.Y = WorldMaxY;
			}
		}

		return Result;
	}

	/** Matches ARecastNavMesh::GetAreaIDColor, and the navmesh config color for the default area. */
	static void GetAreaColors(const FNavigationCursorMesh& Mesh, TArray<FColor>& OutColors,
		TMap<FString, TWeakObjectPtr<UClass>>& ClassCache)
	{
		OutColors.Init(FColor::Red, RECAST_MAX_AREAS);
		for (const TPair<uint8, FString>& Area : Mesh.AreaClasses)
		{
			if (Area.Key >= RECAST_MAX_AREAS)
			{
				continue;
			}

			UClass* AreaClass = FindObject<UClass>(nullptr, *Area.Value);
			const TWeakObjectPtr<UClass>* const CachedClass = ClassCache.Find(Area.Value);
			if (!AreaClass && (!CachedClass || !CachedClass->IsExplicitlyNull()))
			{
				AreaClass = LoadClass<UNavArea>(nullptr, *Area.Value);
				ClassCache.Add(Area.Value, AreaClass);
			}

			const UNavArea* const AreaObject = AreaClass && AreaClass->IsChildOf(UNavArea::StaticClass()) ?
				Cast<UNavArea>(AreaClass->GetDefaultObject()) : nullptr;
			if (AreaObject)
			{
				OutColors[Area.Key] = AreaObject->DrawColor;
			}
		}

		OutColors[RECAST_DEFAULT_AREA] = Mesh.Color.DWColor() > 0 ? Mesh.Color : RecastMeshColor;
	}

	static bool AddLink(const FNavigationCursorMesh& Mesh, const FNavigationRecordedLink& Link, FRecastDebugGeometry& Geometry)
	{
		if (Link.Area >= RECAST_MAX_AREAS)
		{
			return false;
		}

		if (Link.bSegment)
		{
#if WITH_NAVMESH_SEGMENT_LINKS
			FRecastDebugGeometry::FOffMeshSegment& Segment = Geometry.OffMeshSegments.AddDefaulted_GetRef();
			Segment.LeftStart = Link.Start;
			Segment.LeftEnd = Link.SecondaryStart;
			Segment.RightStart = Link.End;
			Segment.RightEnd = Link.SecondaryEnd;
			Segment.AreaID = Link.Area;
			Segment.Direction = Link.bBidirectional ? 1 : 0;
			Segment.ValidEnds = static_cast<uint8>((Link.bValidStart ? FRecastDebugGeometry::OMLE_Left : FRecastDebugGeometry::OMLE_None)
				| (Link.bValidEnd ? FRecastDebugGeometry::OMLE_Right : FRecastDebugGeometry::OMLE_None));
			Geometry.OffMeshSegmentAreas[Link.Area].Add(Geometry.OffMeshSegments.Num() - 1);
			return true;
#else
			return false;
#endif
		}

		FRecastDebugGeometry::FOffMeshLink& OffMeshLink = Geometry.OffMeshLinks.AddDefaulted_GetRef();
		OffMeshLink.Left = Link.Start;
		OffMeshLink.Right = Link.End;
		OffMeshLink.AreaID = Link.Area;
		OffMeshLink.Direction = Link.bBidirectional ? 1 : 0;
		OffMeshLink.ValidEnds = static_cast<uint8>((Link.bValidStart ? FRecastDebugGeometry::OMLE_Left : FRecastDebugGeometry::OMLE_None)
			| (Link.bValidEnd ? FRecastDebugGeometry::OMLE_Right : FRecastDebugGeometry::OMLE_None));
		OffMeshLink.bIsGenerated = Link.bGenerated;
		OffMeshLink.bIsDisabledByGenerator = false;
		// The link snap radius is not recorded; it only sizes the markers of unconnected ends.
		OffMeshLink.Radius = static_cast<float>(Mesh.AgentRadius);
		OffMeshLink.Height = static_cast<float>(Mesh.AgentHeight);
		OffMeshLink.Color = FColor::White;
		return true;
	}

	/** Adds the tile the way FPImplRecastNavMesh::GetDebugGeometryForTile does; a tile being built fills BuiltMeshIndices. */
	static void AddTile(const FNavigationCursorMesh& Mesh, const FNavigationTilePolygons& Polygons, bool bBeingBuilt,
		FRecastDebugGeometry& Geometry)
	{
		const int32 VertexBase = Geometry.MeshVerts.Num();
		Geometry.MeshVerts.Append(Polygons.Vertices);
		for (int32 Index = 0; Index + 2 < Polygons.TriangleIndices.Num(); Index += 3)
		{
			const int32 Polygon = Polygons.TrianglePolygons.IsValidIndex(Index / 3) ? Polygons.TrianglePolygons[Index / 3] : INDEX_NONE;
			const uint8 Area = Polygons.Areas.IsValidIndex(Polygon) ? Polygons.Areas[Polygon] : RECAST_DEFAULT_AREA;
			if (!bBeingBuilt && Area >= RECAST_MAX_AREAS)
			{
				continue;
			}

			TArray<int32>& Indices = bBeingBuilt ? Geometry.BuiltMeshIndices : Geometry.AreaIndices[Area];
			Indices.Add(VertexBase + Polygons.TriangleIndices[Index]);
			Indices.Add(VertexBase + Polygons.TriangleIndices[Index + 1]);
			Indices.Add(VertexBase + Polygons.TriangleIndices[Index + 2]);
		}

		for (int32 Index = 0; Index + 1 < Polygons.BoundaryEdgeIndices.Num(); Index += 2)
		{
			Geometry.NavMeshEdges.Add(Polygons.Vertices[Polygons.BoundaryEdgeIndices[Index]]);
			Geometry.NavMeshEdges.Add(Polygons.Vertices[Polygons.BoundaryEdgeIndices[Index + 1]]);
		}

		for (const FNavigationRecordedLink& Link : Polygons.Links)
		{
			AddLink(Mesh, Link, Geometry);
		}
	}

	static void AddLine(TArray<FDebugRenderSceneProxy::FDebugLine>& Lines, const FVector& Start, const FVector& End,
		const FColor& Color, float Thickness, bool bDashed)
	{
		const int32 Segments = bDashed ? FMath::Clamp(FMath::CeilToInt(FVector::Distance(Start, End) / 50.), 1, 256) : 1;
		for (int32 Segment = 0; Segment < Segments; ++Segment)
		{
			Lines.Emplace(FMath::Lerp(Start, End, static_cast<double>(Segment) / Segments),
				FMath::Lerp(Start, End, (Segment + (bDashed ? 0.55 : 1.)) / Segments), Color, Thickness);
		}
	}

	static void AddBoxLines(TArray<FDebugRenderSceneProxy::FDebugLine>& Lines, const FBox& Box, const FColor& Color,
		float Thickness, bool bDashed)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				FVector Start = Box.Min;
				Start[(Axis + 1) % 3] = (Corner & 1) != 0 ? Box.Max[(Axis + 1) % 3] : Box.Min[(Axis + 1) % 3];
				Start[(Axis + 2) % 3] = (Corner & 2) != 0 ? Box.Max[(Axis + 2) % 3] : Box.Min[(Axis + 2) % 3];
				FVector End = Start;
				End[Axis] = Box.Max[Axis];
				AddLine(Lines, Start, End, Color, Thickness, bDashed);
			}
		}
	}

	static void AddOutline(TArray<FDebugRenderSceneProxy::FDebugLine>& Lines, const FNavigationTilePolygons& Polygons,
		const FVector& Offset, const FColor& Color, bool bDashed)
	{
		for (int32 Index = 0; Index + 1 < Polygons.OutlineIndices.Num(); Index += 2)
		{
			AddLine(Lines, Polygons.Vertices[Polygons.OutlineIndices[Index]] + Offset,
				Polygons.Vertices[Polygons.OutlineIndices[Index + 1]] + Offset, Color, 1.5f, bDashed);
		}
	}

	static void AddTint(TArray<FNavMeshSceneProxyData::FDebugMeshData>& MeshBuilders, const FNavigationTilePolygons& Polygons,
		const FVector& Offset, const FColor& Color)
	{
		FNavMeshSceneProxyData::FDebugMeshData& MeshData = MeshBuilders.AddDefaulted_GetRef();
		MeshData.ClusterColor = Color;
		for (const FVector& Vertex : Polygons.Vertices)
		{
			FNavMeshRenderingHelpers::AddVertex(MeshData, Vertex + Offset, Color);
		}

		for (int32 Index = 0; Index + 2 < Polygons.TriangleIndices.Num(); Index += 3)
		{
			FNavMeshRenderingHelpers::AddTriangleIndices(MeshData, Polygons.TriangleIndices[Index],
				Polygons.TriangleIndices[Index + 1], Polygons.TriangleIndices[Index + 2]);
		}
	}

	/** Fills one polygon of a tile; the triangles are copied so the fill needs no vertices beyond the polygon's own. */
	static void AddPolygonFill(TArray<FNavMeshSceneProxyData::FDebugMeshData>& MeshBuilders, const FNavigationTilePolygons& Polygons,
		int32 PolygonIndex, const FVector& Offset, const FColor& Color)
	{
		FNavMeshSceneProxyData::FDebugMeshData MeshData;
		MeshData.ClusterColor = Color;
		TMap<int32, int32> LocalIndices;
		for (int32 Triangle = 0; Triangle < Polygons.TrianglePolygons.Num(); ++Triangle)
		{
			if (Polygons.TrianglePolygons[Triangle] != PolygonIndex || !Polygons.TriangleIndices.IsValidIndex(Triangle * 3 + 2))
			{
				continue;
			}

			int32 Corners[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Source = Polygons.TriangleIndices[Triangle * 3 + Corner];
				const int32* const Existing = LocalIndices.Find(Source);
				if (Existing)
				{
					Corners[Corner] = *Existing;
				}
				else if (Polygons.Vertices.IsValidIndex(Source))
				{
					Corners[Corner] = MeshData.Vertices.Num();
					LocalIndices.Add(Source, Corners[Corner]);
					FNavMeshRenderingHelpers::AddVertex(MeshData, Polygons.Vertices[Source] + Offset, Color);
				}
				else
				{
					Corners[Corner] = INDEX_NONE;
				}
			}

			if (Corners[0] != INDEX_NONE && Corners[1] != INDEX_NONE && Corners[2] != INDEX_NONE)
			{
				FNavMeshRenderingHelpers::AddTriangleIndices(MeshData, Corners[0], Corners[1], Corners[2]);
			}
		}

		if (!MeshData.Indices.IsEmpty())
		{
			MeshBuilders.Add(MoveTemp(MeshData));
		}
	}
}

namespace UE::Navigation::Rewind
{
	static float GDrawDistanceMeters = 50.f;
	static FAutoConsoleVariableRef CVarDrawDistanceMeters(
		TEXT("NavigationRewind.DrawDistanceMeters"),
		GDrawDistanceMeters,
		TEXT("Distance in meters from the viewport camera within which the Navigation Insights viewport drawing and picking apply: polygons, edges, links, pathfind lines, markers, labels and overlays. The default is 50, like ai.debug.nav.DrawDistance. 0 is unlimited."),
		ECVF_Default);

	struct FViewportPlacedLabels
	{
		FIntPoint ViewSize = FIntPoint::ZeroValue;
		TArray<FNavigationPlacedLabel> Labels;
		uint64 DrawSerial = 0;
	};

	// Every level viewport draws its own labels, so a click must hit-test the labels of the viewport it landed in.
	static TMap<const FRenderTarget*, FViewportPlacedLabels> GPlacedLabelsByViewport;
	static uint64 GPlacedLabelsDrawSerial = 0;
}

double FNavigationDrawRange::GetConfiguredDistance()
{
	return FMath::Max(0., static_cast<double>(UE::Navigation::Rewind::GDrawDistanceMeters)) * 100.;
}

bool FNavigationDrawRange::Contains(const FVector& Point) const
{
	return !IsLimited() || FVector::DistSquared(Camera, Point) <= FMath::Square(Distance);
}

bool FNavigationDrawRange::Contains(const FBox& Box) const
{
	return !IsLimited() || !Box.IsValid || Box.ComputeSquaredDistanceToPoint(Camera) <= FMath::Square(Distance);
}

bool FNavigationDrawRange::ContainsSegment(const FVector& Start, const FVector& End) const
{
	if (!IsLimited())
	{
		return true;
	}

	const FVector Closest = FMath::ClosestPointOnSegment(Camera, Start, End);
	return FVector::DistSquared(Camera, Closest) <= FMath::Square(Distance);
}

bool FNavigationDrawRange::ContainsTile(const FNavigationCursorMesh& Mesh, const FNavigationTileKey& Key,
	const FNavigationCursorTile& Tile, const FVector& Offset) const
{
	const bool bRecorded = Tile.HasCurrentPolygons() && Mesh.IsTileGeometryVisible(Key);
	const FBox TileBounds = bRecorded && Tile.Polygons->FittedBounds.IsValid ? Tile.Polygons->FittedBounds : Tile.Bounds;
	return TileBounds.IsValid && Contains(TileBounds.ShiftBy(Offset));
}

FIntPoint FNavigationDrawRange::GetCameraCell(const FVector& Camera, double CellSize)
{
	const double Size = FMath::Max(CellSize, 1.);
	return FIntPoint(FMath::FloorToInt(Camera.X / Size), FMath::FloorToInt(Camera.Y / Size));
}

double FNavigationDrawRange::GetCellSize(double TileSize)
{
	return FMath::Max(TileSize, 1000.);
}

FNavigationDrawRange FNavigationDrawRange::FromCamera(const FVector& CameraLocation, double CellSize, double ConfiguredDistance)
{
	FNavigationDrawRange Range;
	if (ConfiguredDistance > 0.)
	{
		const double Size = FMath::Max(CellSize, 1.);
		const FIntPoint Cell = GetCameraCell(CameraLocation, Size);
		const int32 ZCell = FMath::FloorToInt(CameraLocation.Z / Size);
		Range.Camera = FVector((Cell.X + 0.5) * Size, (Cell.Y + 0.5) * Size, (ZCell + 0.5) * Size);
		Range.Distance = ConfiguredDistance + Size * 0.8661;
	}

	return Range;
}

const TArray<FNavigationPlacedLabel>& FNavigationRewindLabelHelper::GetPlacedLabels(const FRenderTarget* Viewport,
	FIntPoint& OutViewSize)
{
	static const TArray<FNavigationPlacedLabel> NoLabels;
	const UE::Navigation::Rewind::FViewportPlacedLabels* const Placed =
		UE::Navigation::Rewind::GPlacedLabelsByViewport.Find(Viewport);
	OutViewSize = Placed ? Placed->ViewSize : FIntPoint::ZeroValue;
	return Placed ? Placed->Labels : NoLabels;
}

void FNavigationRewindLabelHelper::SetPlacedLabels(const FRenderTarget* Viewport, FIntPoint ViewSize,
	TArray<FNavigationPlacedLabel>&& PlacedLabels)
{
	TMap<const FRenderTarget*, UE::Navigation::Rewind::FViewportPlacedLabels>& ByViewport =
		UE::Navigation::Rewind::GPlacedLabelsByViewport;
	if (PlacedLabels.IsEmpty())
	{
		ByViewport.Remove(Viewport);
		return;
	}

	// Closed viewports never remove their entry; evicting the least recently drawn one bounds that without tracking
	// viewport lifetimes, and keeps the labels of viewports that still draw.
	if (!ByViewport.Contains(Viewport) && ByViewport.Num() >= 16)
	{
		const FRenderTarget* Oldest = nullptr;
		uint64 OldestSerial = MAX_uint64;
		for (const TPair<const FRenderTarget*, UE::Navigation::Rewind::FViewportPlacedLabels>& Entry : ByViewport)
		{
			if (Entry.Value.DrawSerial < OldestSerial)
			{
				Oldest = Entry.Key;
				OldestSerial = Entry.Value.DrawSerial;
			}
		}
		ByViewport.Remove(Oldest);
	}

	UE::Navigation::Rewind::FViewportPlacedLabels& Placed = ByViewport.FindOrAdd(Viewport);
	Placed.ViewSize = ViewSize;
	Placed.Labels = MoveTemp(PlacedLabels);
	Placed.DrawSerial = ++UE::Navigation::Rewind::GPlacedLabelsDrawSerial;
}

const FRenderTarget* FNavigationRewindLabelHelper::GetLabelViewport(const UCanvas& Canvas)
{
	if (Canvas.SceneView && Canvas.SceneView->Family && Canvas.SceneView->Family->RenderTarget)
	{
		return Canvas.SceneView->Family->RenderTarget;
	}

	return Canvas.Canvas ? Canvas.Canvas->GetRenderTarget() : nullptr;
}

bool FNavigationRewindLabelHelper::FindLabelAt(const TArray<FNavigationPlacedLabel>& PlacedLabels,
	const FVector2D& Pixel, FNavigationPathfindingTarget& OutTarget)
{
	for (int32 Index = PlacedLabels.Num() - 1; Index >= 0; --Index)
	{
		if (PlacedLabels[Index].PixelBounds.IsInside(Pixel))
		{
			OutTarget = PlacedLabels[Index].Target;
			return true;
		}
	}

	return false;
}

void FNavigationRewindLabelHelper::RegisterDebugDrawDelegateInternal()
{
	// FNavMeshSceneProxy names the Navigation show flag, which the Rewind view does not need; Rendering is always set.
	if (State == InitializedState)
	{
		DebugTextDrawingDelegate = FDebugDrawDelegate::CreateRaw(
			this, &FNavigationRewindLabelHelper::HandleRewindDebugLabels);
		DebugTextDrawingDelegateHandle = UDebugDrawService::Register(TEXT("Rendering"), DebugTextDrawingDelegate);
		State = RegisteredState;
	}
}

void FNavigationRewindLabelHelper::HandleRewindDebugLabels(UCanvas* Canvas, APlayerController* PlayerController)
{
	++CanvasCallbackCount;
	HandleDrawDebugLabels(Canvas, PlayerController);
}

void FNavigationRewindLabelHelper::AppendCanvasDiagnostics(TArray<FString>& OutLines) const
{
	OutLines.Add(FString::Printf(
		TEXT("NavigationPathfindCanvas registered=%d callbacks=%llu draws=%llu visible_markers=%d visible_labels=%d"),
		State == RegisteredState, CanvasCallbackCount, CanvasDrawCount, VisibleMarkerCount, VisibleLabelCount));
}

bool FNavigationRewindLabelHelper::ClipDashedLine(FVector2D& Start, FVector2D& End, const FVector2D& ViewportSize)
{
	if (Start.ContainsNaN() || End.ContainsNaN() || ViewportSize.ContainsNaN())
	{
		return false;
	}

	const FVector2D Direction = End - Start;
	if (Direction.ContainsNaN())
	{
		return false;
	}

	double Begin = 0.;
	double Finish = 1.;
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		if (FMath::Abs(Direction[Axis]) <= UE_DOUBLE_SMALL_NUMBER)
		{
			if (Start[Axis] < 0. || Start[Axis] > ViewportSize[Axis])
			{
				return false;
			}
		}
		else
		{
			const double First = -Start[Axis] / Direction[Axis];
			const double Last = (ViewportSize[Axis] - Start[Axis]) / Direction[Axis];
			Begin = FMath::Max(Begin, FMath::Min(First, Last));
			Finish = FMath::Min(Finish, FMath::Max(First, Last));
			if (Begin > Finish)
			{
				return false;
			}
		}
	}

	End = Start + Direction * Finish;
	Start += Direction * Begin;
	return true;
}

bool FNavigationRewindLabelHelper::ClipDashedLineDepth(FVector& Start, FVector& End, double StartDepth, double EndDepth)
{
	if (!FMath::IsFinite(StartDepth) || !FMath::IsFinite(EndDepth) || (StartDepth < 0. && EndDepth < 0.))
	{
		return false;
	}
	if (StartDepth < 0.)
	{
		Start = FMath::Lerp(Start, End, StartDepth / (StartDepth - EndDepth));
	}
	else if (EndDepth < 0.)
	{
		End = FMath::Lerp(Start, End, StartDepth / (StartDepth - EndDepth));
	}
	return true;
}

void FNavigationRewindLabelHelper::DrawDebugLabels(UCanvas* Canvas, APlayerController*)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_CanvasDraw);
	UE::Navigation::Rewind::Perf::FScope PerfScope(UE::Navigation::Rewind::Perf::ESlot::CanvasDraw);
	++CanvasDrawCount;
	VisibleMarkerCount = 0;
	VisibleLabelCount = 0;
	const FSceneView* const View = Canvas ? Canvas->SceneView : nullptr;
	if (!View || !Canvas->Canvas || Canvas->Canvas->IsHitTesting()
		|| (View->Family && View->Family->EngineShowFlags.As<FEditorShowFlags>().HitProxies))
	{
		return;
	}

	const FColor OldDrawColor = Canvas->DrawColor;
	const UFont* const Font = GEngine->GetSmallFont();
	for (const FNavigationPathfindingDrawLine& Line : PathfindingDashedLines)
	{
		FVector WorldStart = Line.Start;
		FVector WorldEnd = Line.End;
		const FVector4 ClipStart = View->WorldToScreen(WorldStart);
		const FVector4 ClipEnd = View->WorldToScreen(WorldEnd);
		// Reversed-Z projection keeps the near half-space at Z <= W, including orthographic views.
		if (!ClipDashedLineDepth(WorldStart, WorldEnd, ClipStart.W - ClipStart.Z, ClipEnd.W - ClipEnd.Z))
		{
			continue;
		}

		const FVector3f Start = UE::DebugDrawHelper::GetScaleAdjustedScreenLocation(Canvas, WorldStart);
		const FVector3f End = UE::DebugDrawHelper::GetScaleAdjustedScreenLocation(Canvas, WorldEnd);
		FVector2D ScreenStart(Start.X, Start.Y);
		FVector2D ScreenEnd(End.X, End.Y);
		if (!ClipDashedLine(ScreenStart, ScreenEnd, FVector2D(Canvas->ClipX, Canvas->ClipY)))
		{
			continue;
		}

		const FVector2D Direction = ScreenEnd - ScreenStart;
		const double Length = Direction.Size();
		const FVector2D Unit = Direction.GetSafeNormal();
		for (double Distance = 0.; Distance < Length; Distance += 6. + FMath::Max(0.f, Line.GapSize))
		{
			FCanvasLineItem Dash(ScreenStart + Unit * Distance, ScreenStart + Unit * FMath::Min(Distance + 6., Length));
			Dash.SetColor(FLinearColor(Line.Color));
			Dash.LineThickness = Line.Thickness;
			Canvas->DrawItem(Dash);
		}
	}

	for (const FNavigationPathfindingDrawPoint& Point : PathfindingMarkers)
	{
		if (!View->ViewFrustum.IntersectPoint(Point.Position))
		{
			continue;
		}

		const FVector3f Screen = UE::DebugDrawHelper::GetScaleAdjustedScreenLocation(Canvas, Point.Position);
		++VisibleMarkerCount;
		const FVector2D Center(Screen.X, Screen.Y);
		const double DPIScale = Canvas->GetDPIScale();
		const double Size = GetCanvasMarkerSize(Point.Size, DPIScale);
		const float StrokeWidth = static_cast<float>(GetCanvasMarkerSize(Point.StrokeWidth, DPIScale));
		const FBox2D Bounds = GetMarkerBounds(Center, Size);
		if (Point.Shape != ENavigationPathfindingMarkerShape::Cross)
		{
			const bool bDiamond = Point.Shape == ENavigationPathfindingMarkerShape::Diamond;
			const int32 Sides = bDiamond ? 4 : 32;
			const FColor Dark = bDiamond ? FColor(23, 34, 44, Point.Color.A) : FColor(21, 33, 45, Point.Color.A);
			FCanvasNGonItem Outer(Center, FVector2D(Size), Sides,
				FLinearColor(bDiamond && Point.StrokeWidth == 3.f ? Dark : Point.Color));
			Canvas->DrawItem(Outer);
			FCanvasNGonItem Inner(Center, FVector2D(FMath::Max(0., Size - StrokeWidth)), Sides,
				FLinearColor(bDiamond ? Point.Color : Dark));
			Canvas->DrawItem(Inner);
			continue;
		}

		FCanvasLineItem Horizontal(Bounds.Min, Bounds.Max);
		Horizontal.SetColor(FLinearColor(Point.Color));
		Horizontal.LineThickness = StrokeWidth;
		Canvas->DrawItem(Horizontal);
		FCanvasLineItem Vertical(FVector2D(Bounds.Min.X, Bounds.Max.Y), FVector2D(Bounds.Max.X, Bounds.Min.Y));
		Vertical.SetColor(FLinearColor(Point.Color));
		Vertical.LineThickness = StrokeWidth;
		Canvas->DrawItem(Vertical);
	}

	TArray<FBox2D> Occupied;
	TArray<FNavigationPlacedLabel> PlacedLabels;
	for (int32 LabelIndex = 0; LabelIndex < Labels.Num(); ++LabelIndex)
	{
		const FDebugRenderSceneProxy::FText3d& Label = Labels[LabelIndex];
		if (View->ViewFrustum.IntersectPoint(Label.Location))
		{
			++VisibleLabelCount;
			const FVector3f ScreenLocation = UE::DebugDrawHelper::GetScaleAdjustedScreenLocation(Canvas, Label.Location);
			FVector2D Position(ScreenLocation.X, ScreenLocation.Y);
			if (LabelIndex >= FirstPathfindingLabel)
			{
				float Width = 0.f;
				float Height = 0.f;
				Canvas->StrLen(Font, Label.Text, Width, Height);
				const FBox2D Bounds = PlaceLabel(Position, FVector2D(Width + 8.f, Height + 6.f),
					FVector2D(Canvas->ClipX, Canvas->ClipY), Occupied);
				Occupied.Add(Bounds);
				const TPair<int32, FNavigationPathfindingTarget>* const LabelTarget = LabelTargets.FindByPredicate(
					[LabelIndex](const TPair<int32, FNavigationPathfindingTarget>& Entry)
					{
						return Entry.Key == LabelIndex;
					});
				if (LabelTarget)
				{
					const double DPIScale = Canvas->GetDPIScale();
					PlacedLabels.Add({FBox2D(Bounds.Min * DPIScale, Bounds.Max * DPIScale), LabelTarget->Value});
				}
				FCanvasTileItem Background(Bounds.Min, Bounds.GetSize(), FLinearColor(0.f, 0.f, 0.f, 0.85f));
				Background.BlendMode = SE_BLEND_Translucent;
				Canvas->DrawItem(Background);
				Position = Bounds.Min + FVector2D(4., 3.);
			}

			Canvas->SetDrawColor(Label.Color);
			const float Scale = SmallLabels.Contains(LabelIndex) ? SmallLabelScale : 1.f;
			Canvas->DrawText(Font, Label.Text, static_cast<float>(Position.X), static_cast<float>(Position.Y), Scale, Scale);
		}
	}

	SetPlacedLabels(GetLabelViewport(*Canvas), FIntPoint(Canvas->SizeX, Canvas->SizeY), MoveTemp(PlacedLabels));
	Canvas->SetDrawColor(OldDrawColor);
}

FBox2D FNavigationRewindLabelHelper::GetMarkerBounds(const FVector2D& Center, double HalfSize)
{
	return FBox2D(Center - FVector2D(HalfSize), Center + FVector2D(HalfSize));
}

double FNavigationRewindLabelHelper::GetCanvasMarkerSize(double PixelSize, double DPIScale)
{
	return PixelSize / FMath::Max(DPIScale, UE_SMALL_NUMBER);
}

FBox2D FNavigationRewindLabelHelper::PlaceLabel(const FVector2D& Anchor, const FVector2D& Size,
	const FVector2D& ViewportSize, const TArray<FBox2D>& Occupied)
{
	const double X = FMath::Clamp(Anchor.X + 12., 0., FMath::Max(0., ViewportSize.X - Size.X));
	const double Y = FMath::Clamp(Anchor.Y + 12., 0., FMath::Max(0., ViewportSize.Y - Size.Y));
	TArray<double> Candidates{Y};
	for (const FBox2D& Bounds : Occupied)
	{
		Candidates.Add(Bounds.Max.Y + 4.);
		Candidates.Add(Bounds.Min.Y - Size.Y - 4.);
	}

	for (const double Candidate : Candidates)
	{
		if (Candidate < 0. || Candidate + Size.Y > ViewportSize.Y)
		{
			continue;
		}

		const FBox2D Bounds(FVector2D(X, Candidate), FVector2D(X, Candidate) + Size);
		if (!Occupied.ContainsByPredicate([&Bounds](const FBox2D& Other)
		{
			return Other.ExpandBy(3.).Intersect(Bounds);
		}))
		{
			return Bounds;
		}
	}

	return FBox2D(FVector2D(X, Y), FVector2D(X, Y) + Size);
}

UNavigationRewindRenderingComponent::UNavigationRewindRenderingComponent()
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetIsVisualizationComponent(true);
	bIsEditorOnly = true;
	bUseEditorCompositing = true;
	SetHiddenInGame(false);
}

FVector UNavigationRewindRenderingComponent::GetDrawOffset(const FNavigationCursorMesh& Mesh, double DrawZOffset)
{
	// FNavMeshSceneProxyData::GatherData separates navmeshes of different agent sizes the same way.
	return FVector(0., 0., DrawZOffset != 0. ? DrawZOffset + Mesh.AgentRadius / 10. : 0.);
}

void UNavigationRewindRenderingComponent::GatherArc(const FVector& Start, const FVector& End,
	const FVector& Offset, TArray<FDebugRenderSceneProxy::FDebugLine>& OutLines)
{
	const FVector Edge = End - Start;
	const double Height = Edge.Size() * 0.25;
	FVector Previous = Start + Offset;
	for (int32 Index = 1; Index <= 8; ++Index)
	{
		const double Fraction = static_cast<double>(Index) / 8.;
		const FVector Point = Start + Edge * Fraction + Offset
			+ FVector(0., 0., Height * 4. * Fraction * (1. - Fraction));
		OutLines.Add(FDebugRenderSceneProxy::FDebugLine(Previous, Point, FColor::White));
		Previous = Point;
	}
}

void UNavigationRewindRenderingComponent::GatherLinkLines(const FNavigationCursorMesh& Mesh,
	const FNavigationRecordedLink& Link, FNavMeshSceneProxyData& OutData)
{
	if (Link.bSegment)
	{
		const FVector Offset = OutData.NavMeshDrawOffset;
		const auto AddArc = [&OutData, Offset](const FVector& Start, const FVector& End)
		{
			GatherArc(Start, End, Offset, OutData.NavLinkLines);
		};
		AddArc(Link.Start, Link.End);
		AddArc(Link.SecondaryStart, Link.SecondaryEnd);
		OutData.NavLinkLines.Add(FDebugRenderSceneProxy::FDebugLine(Link.Start + Offset, Link.SecondaryStart + Offset, FColor::White));
		OutData.NavLinkLines.Add(FDebugRenderSceneProxy::FDebugLine(Link.End + Offset, Link.SecondaryEnd + Offset, FColor::White));
		return;
	}
	FRecastDebugGeometry Geometry;
	if (UE::Navigation::Rewind::AddLink(Mesh, Link, Geometry))
	{
		// Only positions matter here; SetState colors links by area.
		TArray<FColor, TInlineAllocator<RECAST_MAX_AREAS>> AreaColors;
		AreaColors.Init(FColor::White, RECAST_MAX_AREAS);
		const int32 DetailFlags = (1 << static_cast<int32>(ENavMeshDetailFlags::NavLinks))
			| (1 << static_cast<int32>(ENavMeshDetailFlags::FailedNavLinks));
		OutData.GatherFromGeometry(Geometry, AreaColors, DetailFlags,
			Mesh.AgentStepHeight);
	}
}

void UNavigationRewindRenderingComponent::SetState(const FNavigationCursorState& State,
	uint64 NavDataId, const TArray<uint64>& WorldMeshes, const UNavigationRewindSettings& Settings,
	const FString& SelectedSource, const FNavigationLinkKey& HoveredLink,
	const FNavigationPolygonKey& HoveredPolygon, bool bHoverPinned,
	const FNavigationPolygonKey& PointerPolygon, const FNavigationLinkKey& PointerLink,
	const UE::Navigation::FPathfindingRecord* PathfindingQuery,
	const FNavigationPathfindingDrawData* PathfindingDrawData,
	const FNavigationPathfindingTarget* PathfindingTarget,
	const FNavigationPathfindingDrawData* PreviewDrawData,
	const FNavigationPathfindingTarget* HoverTarget, const FNavigationDrawRange& DrawRange, bool bHighlightsOnly)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_RenderingSetState);
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::RenderingSetState);
	ProxyData.Reset();
	LabelHelper.Labels.Reset();
	LabelHelper.LabelTargets.Reset();
	LabelHelper.SmallLabels.Reset();
	LabelHelper.PathfindingMarkers.Reset();
	LabelHelper.PathfindingDashedLines.Reset();
	PathfindingLines.Reset();
	PathfindingMeshes.Reset();
	ViewerWindowCount = 0;
	PolygonTileCount = 0;
	RunningTintedTileCount = 0;
	RunningPolygonOutlineCount = 0;
	RunningBoundsOutlineCount = 0;
	RecordedBounds = FBox(ForceInit);
	DrawAlpha = static_cast<uint8>(FMath::RoundToInt(255. * FMath::Clamp(Settings.OverlayOpacity, 0., 1.)));
	TArray<FDebugRenderSceneProxy::FDebugLine>& Lines = ProxyData.AuxLines;
	TArray<FColor> AreaColors;
	// A viewer window is one box per viewer, so it is drawn for every navmesh a viewer uses, whichever navmesh is
	// selected and however far the camera is.
	const auto AddViewerWindows = [this, &Settings, &Lines, bHighlightsOnly](const FNavigationCursorMesh& Mesh)
	{
		if ((Settings.Overlays & 16) == 0 || bHighlightsOnly)
		{
			return;
		}

		const FVector WindowOffset = GetDrawOffset(Mesh, Settings.DrawZOffset);
		int32 PlayerNumber = 0;
		int32 EditorCameraNumber = 0;
		int32 FirstEditorLabelIndex = INDEX_NONE;
		int32 RenderedViewNumber = 0;
		for (const TPair<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>& Window : Mesh.ViewerWindows)
		{
			const FBox WindowBounds = UE::Navigation::Rewind::GetViewerWindowGeometry(Mesh, Window.Value).Bounds;
			if (!WindowBounds.IsValid)
			{
				continue;
			}

			UE::Navigation::Rewind::AddBoxLines(Lines, WindowBounds.ShiftBy(WindowOffset), FColor::Yellow, 1.f, true);
			const FNavigationViewerSource* const Source = Mesh.ViewerSources.Find(Window.Key);
			const ENavigationViewerKind Kind = Source ? Source->Kind : ENavigationViewerKind::Player;
			FString Label;
			switch (Kind)
			{
			case ENavigationViewerKind::EditorCamera:
				if (++EditorCameraNumber == 1)
				{
					FirstEditorLabelIndex = LabelHelper.Labels.Num();
					Label = TEXT("Navmesh recording: editor camera");
				}
				else
				{
					Label = FString::Printf(TEXT("Navmesh recording: editor camera %d"), EditorCameraNumber);
				}
				break;
			case ENavigationViewerKind::RenderedView:
				Label = FString::Printf(TEXT("Navmesh recording: rendered view %d"), ++RenderedViewNumber);
				break;
			default:
				// Players are numbered, never named: player names and net IDs stay out of the viewport.
				Label = FString::Printf(TEXT("Navmesh recording: player %d"), ++PlayerNumber);
				break;
			}
			LabelHelper.SmallLabels.Add(LabelHelper.Labels.Num());
			LabelHelper.Labels.Emplace(MoveTemp(Label),
				WindowBounds.GetCenter() + WindowOffset, FLinearColor::Yellow);
			RecordedBounds += WindowBounds.ShiftBy(WindowOffset);
			++ViewerWindowCount;
		}
		if (EditorCameraNumber > 1)
		{
			LabelHelper.Labels[FirstEditorLabelIndex].Text = TEXT("Navmesh recording: editor camera 1");
		}
	};
	for (const TPair<uint64, FNavigationCursorMesh>& Mesh : State.Meshes)
	{
		if (Mesh.Value.bRemoved || !WorldMeshes.Contains(Mesh.Key) || DrawAlpha == 0)
		{
			continue;
		}

		if (Settings.bDrawOnlySelectedNavmesh && NavDataId != 0 && Mesh.Key != NavDataId)
		{
			AddViewerWindows(Mesh.Value);
			continue;
		}

		ProxyData.NavMeshDrawOffset = GetDrawOffset(Mesh.Value, Settings.DrawZOffset);
		const FVector Offset = ProxyData.NavMeshDrawOffset;
		FRecastDebugGeometry Geometry;
		TArray<FNavMeshSceneProxyData::FDebugMeshData> Tints;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Value.Tiles)
		{
			// The hover drawing skips the tiles; they are the costly part, and it only outlines the hovered items.
			if (bHighlightsOnly)
			{
				break;
			}

			const FNavigationCursorTile& CursorTile = Tile.Value;
			// Every recorded tile still valid at the cursor draws, from a player's window or captured for a pathfind.
			const bool bRecorded = CursorTile.HasCurrentPolygons() && Mesh.Value.IsTileGeometryVisible(Tile.Key);
			const FBox TileBounds = bRecorded && CursorTile.Polygons->FittedBounds.IsValid ? CursorTile.Polygons->FittedBounds : CursorTile.Bounds;
			if (!DrawRange.ContainsTile(Mesh.Value, Tile.Key, CursorTile, Offset))
			{
				continue;
			}

			const double Age = State.Time - CursorTile.LastRebuilt;
			const bool bRebuilt = Age >= 0. && Age < Settings.RebuiltTileHold && (Settings.Overlays & 8) != 0;
			const bool bQueued = (CursorTile.bQueued || CursorTile.State == ENavigationTileState::Queued) && (Settings.Overlays & 2) != 0;
			const bool bRunning = (CursorTile.bRunning || CursorTile.State == ENavigationTileState::Running) && (Settings.Overlays & 4) != 0;
			const bool bPolygons = bRecorded && (Settings.Overlays & 16) != 0;
			const FColor StateColor = bRunning ? UE::Navigation::Rewind::RunningTileColor : UE::Navigation::Rewind::QueuedTileColor;
			if (bPolygons)
			{
				UE::Navigation::Rewind::AddTile(Mesh.Value, *CursorTile.Polygons, bRunning, Geometry);
				++PolygonTileCount;
				RunningTintedTileCount += bRunning ? 1 : 0;
			}

			if (bRecorded && (bPolygons || bRebuilt || bQueued || bRunning))
			{
				if (bRebuilt)
				{
					UE::Navigation::Rewind::AddTint(Tints, *CursorTile.Polygons, Offset + FVector(0., 0., 1.),
						UE::Navigation::Rewind::RebuiltTileColor.WithAlpha(DrawAlpha));
				}

				if (bQueued || bRunning)
				{
					UE::Navigation::Rewind::AddOutline(Lines, *CursorTile.Polygons, Offset, StateColor, bRunning);
					RunningPolygonOutlineCount += bRunning ? 1 : 0;
				}

				RecordedBounds += TileBounds.ShiftBy(Offset);
			}
			else if (!bRecorded && (bRebuilt || bQueued || bRunning))
			{
				// Without recorded polygons there is no surface to fill, only the tile extent.
				const FColor BoxColor = bQueued || bRunning ? StateColor
					: UE::Navigation::Rewind::RebuiltTileColor.WithAlpha(255);
				UE::Navigation::Rewind::AddBoxLines(Lines, TileBounds.ShiftBy(Offset), BoxColor, 1.5f, bRunning);
				RecordedBounds += TileBounds.ShiftBy(Offset);
				RunningBoundsOutlineCount += bRunning ? 1 : 0;
			}
		}

		if (!Geometry.MeshVerts.IsEmpty() || !Geometry.OffMeshLinks.IsEmpty()
#if WITH_NAVMESH_SEGMENT_LINKS
			|| !Geometry.OffMeshSegments.IsEmpty()
#endif
		)
		{
			UE::Navigation::Rewind::GetAreaColors(Mesh.Value, AreaColors, AreaClassCache);
			ProxyData.GatherFromGeometry(Geometry, AreaColors, UE::Navigation::Rewind::DetailFlags, Mesh.Value.AgentStepHeight);
		}

		// Tints come after the navmesh fill so they blend over it.
		ProxyData.MeshBuilders.Append(MoveTemp(Tints));
		// The pointer entry draws the free cursor's polygon while a card stays pinned on another one.
		struct FPolygonHighlight
		{
			const FNavigationPolygonKey& Key;
			float Thickness;
			bool bFill;
			bool bPointer;
		};
		const FPolygonHighlight PolygonHighlights[] = {
			{HoveredPolygon, bHoverPinned ? UE::Navigation::Rewind::PinnedPolygonThickness : UE::Navigation::Rewind::HoveredPolygonThickness, bHoverPinned, false},
			{PointerPolygon, UE::Navigation::Rewind::HoveredPolygonThickness, false, true}};
		for (const FPolygonHighlight& Highlight : PolygonHighlights)
		{
			if (Highlight.Key.NavDataId != Mesh.Key || (Highlight.bPointer && bHoverPinned && Highlight.Key == HoveredPolygon))
			{
				continue;
			}

			const FNavigationCursorTile* const Tile = Mesh.Value.Tiles.Find(Highlight.Key.Tile);
			const FNavigationTilePolygons* const Polygons = Tile && Tile->HasCurrentPolygons() ? Tile->Polygons.Get() : nullptr;
			// A hovered or selected item is drawn at any distance; the draw distance only limits the bulk drawing.
			if (Tile && Tile->Bounds.IsValid && Highlight.Key.PolygonIndex == INDEX_NONE && bHoverPinned)
			{
				UE::Navigation::Rewind::AddBoxLines(Lines, Tile->Bounds.ShiftBy(Offset), FColor::White, Highlight.Thickness, false);
				RecordedBounds += Tile->Bounds.ShiftBy(Offset);
			}

			if (Polygons && Mesh.Value.IsTileGeometryVisible(Highlight.Key.Tile)
				&& Polygons->Areas.IsValidIndex(Highlight.Key.PolygonIndex))
			{
				const FBox HighlightBounds = Mesh.Value.GetPolygonBounds(Highlight.Key.Tile, Highlight.Key.PolygonIndex);
				if (!HighlightBounds.IsValid)
				{
					continue;
				}

				RecordedBounds += HighlightBounds.ShiftBy(Offset);
				if (Highlight.bFill)
				{
					// Lifted above the rebuilt-tile tint so the fill does not z-fight with it.
					UE::Navigation::Rewind::AddPolygonFill(ProxyData.MeshBuilders, *Polygons, Highlight.Key.PolygonIndex,
						Offset + FVector(0., 0., 2.), UE::Navigation::Rewind::PinnedFillColor);
					RecordedBounds += HighlightBounds.ShiftBy(Offset + FVector(0., 0., 2.));
				}

				TMap<FIntPoint, int32> Edges;
				for (int32 Triangle = 0; Triangle < Polygons->TrianglePolygons.Num(); ++Triangle)
				{
					if (Polygons->TrianglePolygons[Triangle] != Highlight.Key.PolygonIndex
						|| !Polygons->TriangleIndices.IsValidIndex(Triangle * 3 + 2))
					{
						continue;
					}

					for (int32 Edge = 0; Edge < 3; ++Edge)
					{
						const int32 Start = Polygons->TriangleIndices[Triangle * 3 + Edge];
						const int32 End = Polygons->TriangleIndices[Triangle * 3 + (Edge + 1) % 3];
						++Edges.FindOrAdd(FIntPoint(FMath::Min(Start, End), FMath::Max(Start, End)));
					}
				}

				// Interior triangle edges occur twice; the remaining edges outline just this polygon.
				for (const TPair<FIntPoint, int32>& Edge : Edges)
				{
					if (Edge.Value == 1 && Polygons->Vertices.IsValidIndex(Edge.Key.X) && Polygons->Vertices.IsValidIndex(Edge.Key.Y))
					{
						Lines.Emplace(Polygons->Vertices[Edge.Key.X] + Offset, Polygons->Vertices[Edge.Key.Y] + Offset,
							FColor::White, Highlight.Thickness);
					}
				}
			}
		}

		if (bHoverPinned && HoveredPolygon.NavDataId == Mesh.Key && HoveredPolygon.PolygonIndex != INDEX_NONE
			&& (Settings.Overlays & 16) != 0)
		{
			// Finding the connections scans every recorded tile, so they are kept while the polygon and the data stay.
			const bool bConnectionsCurrent = bHasStateIdentity && PinnedConnectionsIdentity == StateIdentity
				&& PinnedConnectionsPolygon == HoveredPolygon && PinnedConnectionsTime == State.Time;
			if (!bConnectionsCurrent)
			{
				PinnedConnections = Mesh.Value.GetPolygonConnections(HoveredPolygon.Tile, HoveredPolygon.PolygonIndex);
				PinnedConnectionsPolygon = HoveredPolygon;
				PinnedConnectionsTime = State.Time;
				PinnedConnectionsIdentity = StateIdentity;
			}

			for (const FNavigationConnection& Connection : PinnedConnections)
			{
				if (Connection.LinkIndex == INDEX_NONE)
				{
					continue;
				}
				const FNavigationRecordedLink& Link = Mesh.Value.Tiles.FindChecked(Connection.Tile).Polygons->Links[Connection.LinkIndex];
				FNavMeshSceneProxyData LinkData;
				LinkData.NavMeshDrawOffset = Offset;
				GatherLinkLines(Mesh.Value, Link, LinkData);
				for (const FDebugRenderSceneProxy::FDebugLine& Line : LinkData.NavLinkLines)
				{
					if (DrawRange.ContainsSegment(Line.Start, Line.End))
					{
						Lines.Emplace(Line.Start, Line.End, FColor(210, 210, 210), UE::Navigation::Rewind::ConnectedLinkThickness);
						// The hover drawing has no tile bounds, so each line must extend the bounds or the view culls it.
						RecordedBounds += Line.Start;
						RecordedBounds += Line.End;
					}
				}
			}
		}
		const TPair<FNavigationLinkKey, float> LinkHighlights[] = {
			{HoveredLink, bHoverPinned ? UE::Navigation::Rewind::PinnedLinkThickness : UE::Navigation::Rewind::HoveredLinkThickness},
			{PointerLink, UE::Navigation::Rewind::HoveredLinkThickness}};
		for (const TPair<FNavigationLinkKey, float>& Highlight : LinkHighlights)
		{
			if (Highlight.Key.NavDataId != Mesh.Key || (Settings.Overlays & 16) == 0
				|| (bHoverPinned && Highlight.Key == HoveredLink && Highlight.Value == UE::Navigation::Rewind::HoveredLinkThickness))
			{
				continue;
			}

			const FNavigationCursorTile* const Tile = Mesh.Value.Tiles.Find(Highlight.Key.Tile);
			if (Tile && Tile->HasCurrentPolygons() && Mesh.Value.IsTileGeometryVisible(Highlight.Key.Tile)
				&& Tile->Polygons->Links.IsValidIndex(Highlight.Key.LinkIndex))
			{
				FNavMeshSceneProxyData LinkData;
				LinkData.NavMeshDrawOffset = Offset;
				GatherLinkLines(Mesh.Value, Tile->Polygons->Links[Highlight.Key.LinkIndex], LinkData);
				for (const FDebugRenderSceneProxy::FDebugLine& Line : LinkData.NavLinkLines)
				{
					Lines.Emplace(Line.Start, Line.End, FColor::White, Highlight.Value);
					RecordedBounds += Line.Start;
					RecordedBounds += Line.End;
				}
			}
		}

		if ((Settings.Overlays & 1) != 0 && !bHighlightsOnly)
		{
			const FNavigationDirtyRequest* LatestSelected = nullptr;
			for (const FNavigationDirtyRequest& Request : Mesh.Value.DirtyRequests)
			{
				if (!SelectedSource.IsEmpty() && Request.Source == SelectedSource && (!LatestSelected || Request.Time > LatestSelected->Time))
				{
					LatestSelected = &Request;
				}
			}
			for (const FNavigationDirtyRequest& Request : Mesh.Value.DirtyRequests)
			{
				const double Age = State.Time - Request.Time;
				const bool bSelected = &Request == LatestSelected;
				// The selected source keeps its latest box for the whole history window, like the rest of the history.
				if (!Request.Bounds.IsValid || (!SelectedSource.IsEmpty() && Request.Source != SelectedSource)
					|| Age >= (bSelected ? Settings.HistoryShownSeconds : Settings.RebuiltTileHold))
				{
					continue;
				}
				const FBox BoxBounds = Request.Bounds.ShiftBy(Offset);
				if (!DrawRange.Contains(BoxBounds))
				{
					continue;
				}
				FColor BoxColor = FNavigationStateModel::GetSourceColor(Request.Source);
				BoxColor.A = 255;
				UE::Navigation::Rewind::AddBoxLines(Lines, BoxBounds, BoxColor, bSelected ? 3.f : 1.f, false);
				const FVector Center = BoxBounds.GetCenter();
				LabelHelper.Labels.Emplace(FString::Printf(TEXT("%s dirtied %d tiles %.1f s ago"),
					*FNavigationObjectResolver::GetDisplayName(Request.SourcePath, Request.Source), Request.TileMarks, Age),
					FVector(Center.X, Center.Y, BoxBounds.Max.Z), FLinearColor(BoxColor));
				RecordedBounds += BoxBounds;
			}
		}
		AddViewerWindows(Mesh.Value);
	}

	for (const FNavMeshSceneProxyData::FDebugMeshData& MeshData : ProxyData.MeshBuilders)
	{
		for (const FDynamicMeshVertex& Vertex : MeshData.Vertices)
		{
			RecordedBounds += FVector(Vertex.Position);
		}
	}

	// Link arcs rise above their tiles.
	for (const FDebugRenderSceneProxy::FDebugLine& Line : ProxyData.NavLinkLines)
	{
		RecordedBounds += Line.Start;
		RecordedBounds += Line.End;
	}

	LabelHelper.FirstPathfindingLabel = LabelHelper.Labels.Num();
	const uint8 PathAlpha = FMath::Max<uint8>(DrawAlpha, 230);
	const FNavigationPathfindingDrawData* DrawSets[] = {PathfindingDrawData, PreviewDrawData};
	for (const FNavigationPathfindingDrawData* Data : DrawSets)
	{
		const bool bPreview = Data == PreviewDrawData;
		if (!Data || !DrawAlpha)
		{
			continue;
		}

		const auto Matches = [Data](const FNavigationPathfindingTarget* Selection, const FNavigationPathfindingTarget& Target)
		{
			const bool bReferenceItem = Target.Kind == ENavigationPathfindingTargetKind::Polygon
				|| Target.Kind == ENavigationPathfindingTargetKind::Link;
			if (!Selection || Target.Query != Selection->Query)
			{
				return false;
			}

			return Selection->Kind == ENavigationPathfindingTargetKind::Query ?
				Target.Kind == ENavigationPathfindingTargetKind::Segment || Target.Kind == ENavigationPathfindingTargetKind::Link :
				Target.Kind == Selection->Kind && (bReferenceItem ?
					Target.ItemId == Selection->ItemId
						&& (Target.Kind != ENavigationPathfindingTargetKind::Link || (Selection->LinkInstance.IsSet() ?
							Data->Links.IsValidIndex(Target.Index) && Selection->MatchesLink(Data->Links[Target.Index]) :
							Target.Index == Selection->Index)) :
					Target.Index == Selection->Index);
		};
		// The selected pathfind draws its path at any distance. Its polygons, outlines and fill, follow the draw distance
		// like the navmesh. An item under the cursor is also drawn beyond it.
		const bool bAlwaysDraw = !bPreview;
		const auto IsDrawn = [bAlwaysDraw, HoverTarget, Matches](
			const FNavigationPathfindingTarget& Target, bool bInRange)
		{
			return (bAlwaysDraw && Target.Kind != ENavigationPathfindingTargetKind::Polygon) || bInRange
				|| Matches(HoverTarget, Target);
		};
		const bool bWholePathfind = !bPreview && PathfindingTarget
			&& PathfindingTarget->Query == Data->Query
			&& PathfindingTarget->Kind == ENavigationPathfindingTargetKind::Query;
		const auto GetThickness = [PathfindingTarget, HoverTarget, Matches, bWholePathfind, bPreview](
			const FNavigationPathfindingTarget& Target, float Thickness)
		{
			if (Target.Kind == ENavigationPathfindingTargetKind::DestinationGap
				&& (Matches(PathfindingTarget, Target) || Matches(HoverTarget, Target)))
			{
				return 6.f;
			}

			return !bWholePathfind && Matches(PathfindingTarget, Target) ? 12.f :
				Matches(HoverTarget, Target) ? 8.f :
				!bPreview && (Target.Kind == ENavigationPathfindingTargetKind::Segment ||
					Target.Kind == ENavigationPathfindingTargetKind::Link) ? 6.f : Thickness;
		};
		const bool bGapEmphasis = (PathfindingTarget && PathfindingTarget->Query == Data->Query
			&& PathfindingTarget->Kind == ENavigationPathfindingTargetKind::DestinationGap)
			|| (HoverTarget && HoverTarget->Query == Data->Query
				&& HoverTarget->Kind == ENavigationPathfindingTargetKind::DestinationGap);
		const auto GetColor = [PathfindingTarget, HoverTarget, PathAlpha, Matches, bWholePathfind,
			bGapEmphasis, PathPointCount = Data->PathPointCount](
			const FNavigationPathfindingTarget& Target, FColor Color)
		{
			const bool bGapEndpoint = bGapEmphasis && (Target.Kind == ENavigationPathfindingTargetKind::RequestedEnd
				|| (Target.Kind == ENavigationPathfindingTargetKind::Point && Target.Index == PathPointCount - 1));
			if (Target.Kind != ENavigationPathfindingTargetKind::DestinationGap
				&& (bGapEndpoint || (!bWholePathfind && Matches(PathfindingTarget, Target)) || Matches(HoverTarget, Target)))
			{
				Color = FColor::White;
			}

			Color.A = PathAlpha;
			return Color;
		};

		for (const FNavigationPathfindingDrawLine& Line : Data->Lines)
		{
			if (IsDrawn(Line.Target, DrawRange.ContainsSegment(Line.Start, Line.End)))
			{
				PathfindingLines.Emplace(Line.Start, Line.End, GetColor(Line.Target, Line.Color), GetThickness(Line.Target, Line.Thickness));
			}
		}
		for (const FNavigationPathfindingDrawLine& Line : Data->DashedLines)
		{
			if (!IsDrawn(Line.Target, DrawRange.ContainsSegment(Line.Start, Line.End)))
			{
				continue;
			}

			FNavigationPathfindingDrawLine Dash = Line;
			Dash.Color = GetColor(Line.Target, Line.Color);
			Dash.Thickness = GetThickness(Line.Target, Line.Thickness);
			LabelHelper.PathfindingDashedLines.Add(MoveTemp(Dash));
		}

		if (!Data->Triangles.IsEmpty())
		{
			FDebugRenderSceneProxy::FMesh Corridor;
			Corridor.Color = FColor(102, 148, 179, 46);
			for (const FNavigationPathfindingDrawTriangle& Triangle : Data->Triangles)
			{
				if (!DrawRange.Contains(FBox(TArray<FVector>{Triangle.A, Triangle.B, Triangle.C}))
					&& !Matches(HoverTarget, Triangle.Target))
				{
					continue;
				}

				const uint32 FirstVertex = static_cast<uint32>(Corridor.Vertices.Num());
				for (const FVector& Position : {Triangle.A, Triangle.B, Triangle.C})
				{
					Corridor.Indices.Add(static_cast<uint32>(Corridor.Vertices.Num()));
					Corridor.Vertices.Emplace(FVector3f(Position));
					Corridor.Box += Position;
				}
				if (Triangle.Target.Kind == ENavigationPathfindingTargetKind::Link)
				{
					Corridor.Indices.Append({FirstVertex, FirstVertex + 2, FirstVertex + 1});
				}
			}
			if (!Corridor.Indices.IsEmpty())
			{
				PathfindingMeshes.Add(MoveTemp(Corridor));
			}
		}

		const bool bQueryHovered = HoverTarget && HoverTarget->Query == Data->Query
			&& HoverTarget->Kind == ENavigationPathfindingTargetKind::Query;
		for (const FNavigationPathfindingDrawPoint& Point : Data->Points)
		{
			const bool bRoleHovered = Algo::AnyOf(Point.Roles, [HoverTarget, &Matches](const FNavigationPathfindingTarget& Role)
			{
				return Matches(HoverTarget, Role);
			});
			if (!IsDrawn(Point.Target, DrawRange.Contains(Point.Position)) && !bRoleHovered && !bQueryHovered)
			{
				continue;
			}

			FColor Color = GetColor(Point.Target, Point.Color);
			FNavigationPathfindingDrawPoint Marker = Point;
			Marker.StrokeWidth = GetThickness(Point.Target, Point.StrokeWidth);
			for (const FNavigationPathfindingTarget& Role : Point.Roles)
			{
				if (Matches(PathfindingTarget, Role) || Matches(HoverTarget, Role))
				{
					Color = GetColor(Role, Color);
					Marker.StrokeWidth = FMath::Max(Marker.StrokeWidth, GetThickness(Role, Point.StrokeWidth));
				}
			}

			Marker.Color = Color;
			if (Data->IsMarkerVisible(Point, PathfindingTarget) || Data->IsMarkerVisible(Point, HoverTarget))
			{
				LabelHelper.PathfindingMarkers.Add(MoveTemp(Marker));
			}

			if (Data->IsMarkerVisible(Point, PathfindingTarget) && !Point.Label.IsEmpty())
			{
				LabelHelper.Labels.Emplace(Point.Label.ToString(), Point.Position, FLinearColor(Color));
				LabelHelper.LabelTargets.Emplace(LabelHelper.Labels.Num() - 1, Point.Target);
			}
			else if (Data->IsMarkerVisible(Point, PathfindingTarget) && Point.Label.IsEmpty()
				&& (Matches(PathfindingTarget, Point.Target) || Matches(HoverTarget, Point.Target)))
			{
				LabelHelper.Labels.Emplace(UE::Navigation::Rewind::GetPathfindingItemTitle(
					Point.Target, Data->PathPointCount).ToString(), Point.Position, FLinearColor(Color));
				LabelHelper.LabelTargets.Emplace(LabelHelper.Labels.Num() - 1, Point.Target);
			}
		}

		RecordedBounds += Data->Bounds;
	}
	if (!PathfindingDrawData && PathfindingQuery && DrawAlpha && !bHighlightsOnly)
	{
		TArray<FDebugRenderSceneProxy::FDebugLine>& PathLines = PathfindingLines;
		const UE::Navigation::FPathfindingRecord& Query = *PathfindingQuery;
		// The pathfind draw data offsets by the navmesh agent radius, so this fallback does the same.
		const FNavigationCursorMesh* const QueryMesh = State.Meshes.Find(Query.NavDataId);
		const FVector Offset = QueryMesh ? GetDrawOffset(*QueryMesh, Settings.DrawZOffset)
			: FVector(0., 0., Settings.DrawZOffset != 0. ? Settings.DrawZOffset + Query.AgentRadius / 10. : 0.);
		FColor ResultColor(134, 185, 239);
		ResultColor.A = PathAlpha;
		const auto AddMarker = [this, &Offset](const FVector& Location, double Size, FColor Color)
		{
			const FVector Center = Location + Offset;
			FNavigationPathfindingDrawPoint* const Existing = LabelHelper.PathfindingMarkers.FindByPredicate([&Center](const FNavigationPathfindingDrawPoint& Point)
			{
				return Point.Position.Equals(Center, UE::Navigation::Rewind::PathfindingMarkerTolerance);
			});
			if (Existing)
			{
				Existing->Size = FMath::Max(Existing->Size, Size);
				Existing->Color = Color;
			}
			else
			{
				LabelHelper.PathfindingMarkers.Add({Center, {}, Size, Color});
			}
			RecordedBounds += FBox(Center - FVector(Size), Center + FVector(Size));
			return Existing ? Existing : &LabelHelper.PathfindingMarkers.Last();
		};
		TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
		const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query.IsPointsPacked()
			? (UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
			: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query.Points);
		const FColor EndpointColor = Query.bPartial ? FColor(242, 200, 121, PathAlpha) :
			Query.Result == static_cast<uint8>(ENavigationQueryResult::Success) ? FColor(255, 255, 255, PathAlpha) :
			FColor(239, 158, 172, PathAlpha);
		const bool bSameStart = !QueryPoints.IsEmpty() && FVector::DistSquared(Query.Start, QueryPoints[0].Location)
			<= FMath::Square(UE::Navigation::Rewind::PathfindingMarkerTolerance);
		const bool bSameEnd = !QueryPoints.IsEmpty() && FVector::DistSquared(Query.End, QueryPoints.Last().Location)
			<= FMath::Square(UE::Navigation::Rewind::PathfindingMarkerTolerance);
		AddMarker(Query.Start, 9., EndpointColor);
		AddMarker(Query.End, 11., EndpointColor)->Shape = ENavigationPathfindingMarkerShape::Diamond;
		const bool bSameEnds = Query.Start.Equals(Query.End, UE::Navigation::Rewind::PathfindingMarkerTolerance);
		LabelHelper.Labels.Emplace(bSameEnds && bSameStart && bSameEnd ? FString(TEXT("Start / End")) :
			bSameStart ? FString(TEXT("Start")) : FString(TEXT("Requested start")),
			Query.Start + Offset, FLinearColor(EndpointColor));
		if (!bSameEnds)
		{
			LabelHelper.Labels.Emplace(bSameEnd ? FString(TEXT("End")) : FString(TEXT("Requested destination")),
				Query.End + Offset, FLinearColor(ResultColor));
		}
		for (int32 PointIndex = 0; PointIndex < QueryPoints.Num(); ++PointIndex)
		{
			const bool bSelectedPoint = PathfindingTarget && PathfindingTarget->Kind == ENavigationPathfindingTargetKind::Point
				&& PathfindingTarget->Index == PointIndex;
			if ((PointIndex == 0 || PointIndex + 1 == QueryPoints.Num() || bSelectedPoint)
				&& !(PointIndex == 0 && bSameStart) && !(PointIndex + 1 == QueryPoints.Num() && bSameEnd))
			{
				AddMarker(QueryPoints[PointIndex].Location, 5., FColor(255, 255, 255, PathAlpha));
			}
			if (PointIndex > 0)
			{
				PathLines.Emplace(QueryPoints[PointIndex - 1].Location + Offset,
					QueryPoints[PointIndex].Location + Offset, ResultColor, 6.f);
			}
		}

		if (Query.bPartial && !QueryPoints.IsEmpty() && !bSameEnd)
		{
			const FVector End = QueryPoints.Last().Location + Offset;
			FColor PartialColor(242, 200, 121, PathAlpha);
			const FBox PartialBounds(End - FVector(12.), End + FVector(12.));
			AddMarker(QueryPoints.Last().Location, 8., PartialColor);
			LabelHelper.Labels.Emplace(FString::Printf(TEXT("Returned end #%llu"), Query.Id), End, FLinearColor(PartialColor));
			RecordedBounds += PartialBounds;
		}

		const FVector& Extent = Query.Diagnostics.Extent;
		if (Query.Diagnostics.Stage >= ENavigationPathfindingStage::StartProjection
			&& Extent.X >= 0. && Extent.Y >= 0. && Extent.Z >= 0. && !Extent.IsNearlyZero())
		{
			const FVector Centers[] = {Query.Start + Offset, Query.End + Offset};
			for (const FVector& Center : Centers)
			{
				const FBox ProjectionBounds(Center - Extent, Center + Extent);
				UE::Navigation::Rewind::AddBoxLines(PathLines, ProjectionBounds, ResultColor, 1.f, true);
				RecordedBounds += ProjectionBounds;
			}
		}
	}

	for (const FDebugRenderSceneProxy::FDebugLine& Line : ProxyData.AuxLines)
	{
		RecordedBounds += Line.Start;
		RecordedBounds += Line.End;
	}

	ProxyData.Bounds = RecordedBounds;
	ProxyData.bDataGathered = true;
	ProxyData.bNeedsNewData = false;
	UpdateBounds();
	MarkRenderStateDirty();
}

void UNavigationRewindRenderingComponent::CollectDiagnostics(const FNavigationCursorState& State,
	uint64 NavDataId, const TArray<uint64>& WorldMeshes, const UNavigationRewindSettings& Settings,
	bool bDiagnosticsEnabled, TArray<FString>& OutLines) const
{
	if (!bDiagnosticsEnabled)
	{
		return;
	}

	constexpr int32 MeshLimit = 16;
	constexpr int32 WindowLimit = 32;
	int32 MeshSamples = 0;
	int32 WindowSamples = 0;
	int32 EmittedSamples = 0;
	const uint8 Alpha = static_cast<uint8>(FMath::RoundToInt(
		255. * FMath::Clamp(Settings.OverlayOpacity, 0., 1.)));
	for (const TPair<uint64, FNavigationCursorMesh>& Mesh : State.Meshes)
	{
		if (MeshSamples == MeshLimit)
		{
			break;
		}

		++MeshSamples;
		const bool bWrongWorld = !WorldMeshes.Contains(Mesh.Key);
		const bool bWrongSelection = Settings.bDrawOnlySelectedNavmesh
			&& NavDataId != 0 && Mesh.Key != NavDataId;
		const bool bPolygonOverlay = (Settings.Overlays & 16) != 0;
		const bool bEligible = !Mesh.Value.bRemoved && !bWrongWorld && !bWrongSelection && Alpha != 0;
		OutLines.Add(FString::Printf(
			TEXT("NavigationDrawMesh mesh=%llu removed=%d wrong_world=%d selection_rejected=%d ")
			TEXT("opacity_rejected=%d polygon_overlay_rejected=%d eligible=%d selected=%llu ")
			TEXT("selected_only=%d opacity=%g alpha=%u overlays=%d windows=%d"),
			Mesh.Key, Mesh.Value.bRemoved, bWrongWorld, bWrongSelection, Alpha == 0,
			!bPolygonOverlay, bEligible, NavDataId, Settings.bDrawOnlySelectedNavmesh,
			Settings.OverlayOpacity, static_cast<uint32>(Alpha), Settings.Overlays,
			Mesh.Value.ViewerWindows.Num()));
		for (const TPair<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>& Window :
			Mesh.Value.ViewerWindows)
		{
			if (WindowSamples == WindowLimit)
			{
				break;
			}

			++WindowSamples;
			const UE::Navigation::Rewind::FViewerWindowGeometry Geometry =
				UE::Navigation::Rewind::GetViewerWindowGeometry(Mesh.Value, Window.Value);
			const FBox& WindowBounds = Geometry.Bounds;

			const bool bEmitted = !Mesh.Value.bRemoved && !bWrongWorld && Alpha != 0 && bPolygonOverlay && WindowBounds.IsValid;
			const FVector FittedMin = WindowBounds.IsValid ? WindowBounds.Min : FVector::ZeroVector;
			const FVector FittedMax = WindowBounds.IsValid ? WindowBounds.Max : FVector::ZeroVector;
			EmittedSamples += bEmitted ? 1 : 0;
			OutLines.Add(FString::Printf(
				TEXT("NavigationDrawWindow mesh=%llu viewer=%llu min_xy=(%d,%d) max_xy=(%d,%d) ")
				TEXT("removed=%d wrong_world=%d selection_rejected=%d opacity_rejected=%d ")
				TEXT("polygon_overlay_rejected=%d intersecting_polygon_tiles=%d ")
				TEXT("valid_fitted_bounds=%d window_bounds_valid=%d ")
				TEXT("fitted_min=(%g,%g,%g) fitted_max=(%g,%g,%g) emitted=%d"),
				Mesh.Key, Window.Key, Window.Value.Key.X, Window.Value.Key.Y,
				Window.Value.Value.X, Window.Value.Value.Y, Mesh.Value.bRemoved,
				bWrongWorld, bWrongSelection, Alpha == 0, !bPolygonOverlay,
				Geometry.IntersectingTiles, Geometry.ValidFittedBounds, WindowBounds.IsValid,
				FittedMin.X, FittedMin.Y, FittedMin.Z, FittedMax.X, FittedMax.Y, FittedMax.Z, bEmitted));
		}
	}

	OutLines.Add(FString::Printf(
		TEXT("NavigationDrawSamples meshes=%d total_meshes=%d mesh_limit=%d windows=%d ")
		TEXT("window_limit=%d current_emitted_samples=%d rendered_windows=%d"),
		MeshSamples, State.Meshes.Num(), MeshLimit, WindowSamples, WindowLimit,
		EmittedSamples, ViewerWindowCount));
	// Running tiles with polygons get the engine's being-built tint; only a running tile without polygons gets a box.
	OutLines.Add(FString::Printf(
		TEXT("NavigationDrawProxy proxy=%s detail_flags=%d polygon_tiles=%d running_tinted_tiles=%d ")
		TEXT("running_polygon_outlines=%d running_empty_bounds_outlines=%d mesh_builders=%d aux_lines=%d"),
		SceneProxy ? TEXT("FNavMeshSceneProxy") : TEXT("none"), UE::Navigation::Rewind::DetailFlags,
		PolygonTileCount, RunningTintedTileCount, RunningPolygonOutlineCount, RunningBoundsOutlineCount,
		ProxyData.MeshBuilders.Num(), ProxyData.AuxLines.Num()));
	struct FStrokeSummary
	{
		FColor Color;
		float Thickness;
		int32 Count;
	};
	TArray<FStrokeSummary> Strokes;
	for (const FDebugRenderSceneProxy::FDebugLine& Line : PathfindingLines)
	{
		FStrokeSummary* const Summary = Strokes.FindByPredicate([&Line](const FStrokeSummary& Stroke)
		{
			return Stroke.Color == Line.Color && Stroke.Thickness == Line.Thickness;
		});
		if (Summary)
		{
			++Summary->Count;
		}
		else
		{
			Strokes.Add({Line.Color, Line.Thickness, 1});
		}
	}

	for (const FStrokeSummary& Stroke : Strokes)
	{
		OutLines.Add(FString::Printf(
			TEXT("NavigationPathfindStroke rgba=(%u,%u,%u,%u) width=%.1f count=%d"),
			Stroke.Color.R, Stroke.Color.G, Stroke.Color.B, Stroke.Color.A, Stroke.Thickness, Stroke.Count));
	}

	for (const FNavigationPathfindingDrawLine& Gap : LabelHelper.PathfindingDashedLines)
	{
		OutLines.Add(FString::Printf(
			TEXT("NavigationPathfindDash pathfind=%llu kind=%d rgba=(%u,%u,%u,%u) width=%.1f start=%s end=%s"),
			Gap.Target.Query.QueryId, static_cast<int32>(Gap.Target.Kind),
			Gap.Color.R, Gap.Color.G, Gap.Color.B, Gap.Color.A, Gap.Thickness,
			*Gap.Start.ToCompactString(), *Gap.End.ToCompactString()));
	}

	constexpr int32 MarkerLimit = 32;
	const int32 MarkerCount = LabelHelper.PathfindingMarkers.Num();
	int32 MarkerSamples = 0;
	for (int32 MarkerIndex = 0; MarkerIndex < MarkerCount; ++MarkerIndex)
	{
		const FNavigationPathfindingDrawPoint& Marker = LabelHelper.PathfindingMarkers[MarkerIndex];
		if (MarkerIndex >= MarkerLimit && Marker.Label.IsEmpty())
		{
			continue;
		}

		++MarkerSamples;
		OutLines.Add(FString::Printf(
			TEXT("NavigationPathfindMarker pathfind=%llu kind=%d index=%d item_id=%llu position=%s size=%.1f width=%.1f shape=%d merged=%d roles=%d label=\"%s\""),
			Marker.Target.Query.QueryId, static_cast<int32>(Marker.Target.Kind), Marker.Target.Index,
			Marker.Target.ItemId, *Marker.Position.ToCompactString(), Marker.Size, Marker.StrokeWidth,
			static_cast<int32>(Marker.Shape), Marker.bMerged, Marker.Roles.Num(), *Marker.Label.ToString()));
	}

	OutLines.Add(FString::Printf(TEXT("NavigationPathfindRender lines=%d stroke_groups=%d dashes=%d markers=%d marker_samples=%d first_marker_limit=%d includes_labels=1"),
		PathfindingLines.Num(), Strokes.Num(), LabelHelper.PathfindingDashedLines.Num(),
		MarkerCount, MarkerSamples, MarkerLimit));
	LabelHelper.AppendCanvasDiagnostics(OutLines);
}

FPrimitiveSceneProxy* UNavigationRewindRenderingComponent::CreateSceneProxy()
{
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::RenderingCreateSceneProxy);
	if (ProxyData.MeshBuilders.IsEmpty() && ProxyData.NavMeshEdgeLines.IsEmpty()
		&& ProxyData.NavLinkLines.IsEmpty() && ProxyData.AuxLines.IsEmpty()
		&& PathfindingLines.IsEmpty() && PathfindingMeshes.IsEmpty()
		&& LabelHelper.PathfindingDashedLines.IsEmpty() && LabelHelper.PathfindingMarkers.IsEmpty())
	{
		return nullptr;
	}

	// Rewind annotations and links must not inherit the live navmesh's distance cutoff.
	TArray<FDebugRenderSceneProxy::FDebugLine> AnnotationLines = MoveTemp(ProxyData.AuxLines);
	TArray<FDebugRenderSceneProxy::FDebugLine> LinkLines = MoveTemp(ProxyData.NavLinkLines);
	FNavMeshSceneProxy* const Proxy = new FNavMeshSceneProxy(this, &ProxyData, true);
	Proxy->Lines = PathfindingLines;
	Proxy->Lines.Append(AnnotationLines);
	Proxy->Lines.Append(LinkLines);
	Proxy->Meshes.Append(PathfindingMeshes);
	ProxyData.AuxLines = MoveTemp(AnnotationLines);
	ProxyData.NavLinkLines = MoveTemp(LinkLines);
	if (bDrawsLabels)
	{
		LabelHelper.InitDelegateHelper(Proxy);
		LabelHelper.ProcessDeferredRegister();
	}
	return Proxy;
}

void UNavigationRewindRenderingComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::RenderingCreateRenderState);
	Super::CreateRenderState_Concurrent(Context);
	// Labels belong to the dirty boxes the proxy draws, so they register only with a proxy. A deferred request
	// registers only when CreateSceneProxy creates one.
	if (bDrawsLabels && (Context || SceneProxy))
	{
		LabelHelper.RequestRegisterDebugDrawDelegate(Context);
	}
}

void UNavigationRewindRenderingComponent::DestroyRenderState_Concurrent()
{
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::RenderingDestroyRenderState);
	LabelHelper.UnregisterDebugDrawDelegate();
	Super::DestroyRenderState_Concurrent();
}

FBoxSphereBounds UNavigationRewindRenderingComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return RecordedBounds.IsValid ? FBoxSphereBounds(RecordedBounds) :
		FBoxSphereBounds(FVector::ZeroVector, FVector::ZeroVector, 0.);
}
