// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestRenderingComponent.h"
#include "ShowFlags/ViewModeShowFlags.h"
#include "ShowFlags/EditorShowFlags.h"
#include "CanvasItem.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreGlobals.h"
#include "DebugRenderSceneProxy.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "GameFramework/Actor.h"
#include "Math/Box.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Color.h"
#include "Math/ColorList.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathArcNavMeshPath.h"
#include "NavDrivablePathTestingActor.h"
#include "NavDrivablePathTypes.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/RecastNavMesh.h"
#include "SceneView.h"
#include "ShowFlags.h"
#include "Templates/Tuple.h"

FBoxSphereBounds UNavDrivablePathTestRenderingComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBox Box(ForceInit);
	const ANavDrivablePathTestingActor* const Actor = Cast<ANavDrivablePathTestingActor>(GetOwner());
	if (Actor != nullptr)
	{
		// The capsule, not GetComponentsBoundingBox: that would union this component's own previous bounds and grow on every search. Its
		// bounds are computed here from its transform and shape, since the capsule's own deferred update writes its cached Bounds while
		// the deferred updates of a frame run in parallel.
		const UCapsuleComponent* const Capsule = Actor->GetCapsuleComponent();
		Box = Capsule != nullptr ? Capsule->CalcBounds(Capsule->GetComponentTransform()).GetBox()
			: FBox(Actor->GetActorLocation(), Actor->GetActorLocation());
		// Only a live LastPath has plan geometry to draw.
		if (Actor->LastPath.IsValid())
		{
			for (const FNavPathPoint& Point : Actor->LastPath->GetPathPoints())
			{
				Box += Point.Location;
			}

			for (const FNavPathPoint& Point : Actor->GetNavMeshPathPoints())
			{
				Box += Point.Location;
			}

			// The plan's geometry is planar; it is drawn within the querying extent of the actor's height.
			const FVector Extent(0., 0., Actor->QueryingExtent.Z);
			for (const FVector2D& Point : Actor->GetPlanDebugGeometry().Route)
			{
				Box += FVector(Point, Actor->GetActorLocation().Z) - Extent;
				Box += FVector(Point, Actor->GetActorLocation().Z) + Extent;
			}

			// The outlined polygons are drawn whole, and a free-space polygon is kept when any point of it is within the free-space range
			// of the route, so its far vertices can lie past the expansion below; their box came with the plan (GetPlanPolygonBounds), since
			// a frame's deferred updates run in parallel and the navmesh is not read here.
			Box += Actor->GetPlanPolygonBounds();

			// Stations reach at most the free-space range from the route, and the direction arrows their length from the path's ends; the
			// projection onto the navmesh moves a planar point up to the querying extent sideways (FArcPathDrawing::ProjectOntoNavMesh).
			const double ArrowLength = UE::NavDrivablePath::FArcNavMeshPath::DirectionArrowLengthUU;
			const double ProjectionReach = FMath::Max(Actor->QueryingExtent.X, Actor->QueryingExtent.Y);
			Box = Box.ExpandBy(FMath::Max<double>(Actor->PlanParams.GetFreeSpaceRange(), ArrowLength) + ProjectionReach);
		}
	}

	return FBoxSphereBounds(Box);
}

#if UE_ENABLE_DEBUG_DRAWING
namespace UE::NavDrivablePath::Private
{
	class FArcNavMeshPathSceneProxy final : public FDebugRenderSceneProxy
	{
	public:
		explicit FArcNavMeshPathSceneProxy(const UPrimitiveComponent* InComponent)
			: FDebugRenderSceneProxy(InComponent)
		{
			ViewFlagName = TEXT("Navigation");
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			// Drawn whenever the component is shown, like the engine's FNavTestSceneProxy; only the card label waits for the Navigation show flag.
			Result.bDrawRelevance = IsShown(View);
			Result.bDynamicRelevance = true;
			Result.bSeparateTranslucency = Result.bNormalTranslucency = IsShown(View) && GIsEditor;
			return Result;
		}
	};

	/**
	 * Builds the proxy's lines from the actor's path and plan geometry on the game thread, where every navmesh read happens. The
	 * actor, proxy and navmesh it refers to outlive it; it owns none of them.
	 */
	struct FArcPathDrawing
	{
		FArcPathDrawing(const ANavDrivablePathTestingActor* const InActor, FArcNavMeshPathSceneProxy& InProxy)
			: Actor(InActor)
			, Proxy(InProxy)
			// Reads the path's navmesh, since an agent-property edit can replace the actor's MyNavData without a new search.
			, NavMesh(InActor->LastPath.IsValid() ? Cast<ARecastNavMesh>(InActor->LastPath->GetNavigationDataUsed()) : nullptr)
			, Filter(InActor->LastPath.IsValid() ? InActor->LastPath->GetFilter() : nullptr)
			, ReferenceLocation(InActor->GetActorLocation())
			, ProjectionExtent(InActor->QueryingExtent)
			, Offset(NavigationDebugDrawing::PathOffset)
		{
		}

		/** Draws nothing without a path, so a cleared search leaves no stale lines. */
		void DrawAll()
		{
			const FArcNavMeshPath* const Path = Actor->LastPath.IsValid() ? Actor->LastPath->CastPath<FArcNavMeshPath>() : nullptr;
			if (Path == nullptr)
			{
				return;
			}

			const FPlanDebugGeometry& Geometry = Actor->GetPlanDebugGeometry();
			if (Actor->bDrawNavMeshPath)
			{
				DrawNavMeshPath(Actor->GetNavMeshPathPoints());
			}

			if (Path->HasArcPath())
			{
				if (Actor->bDrawArcPath)
				{
					DrawArcPath(*Path);
				}

				if (Actor->bDrawCorridor)
				{
					DrawPolyOutlines(Path->GetPlanResult().PathCorridor, CorridorColor, CorridorThickness, CorridorOffsetScale);
				}
			}

			if (Actor->bDrawStartAndGoalDirections)
			{
				DrawStartAndGoalDirections(*Path);
			}

			if (Actor->bDrawFreeSpace)
			{
				DrawPolyOutlines(Path->GetPlanResult().FreeSpacePolys, FreeSpaceColor, FreeSpaceThickness, FreeSpaceOffsetScale);
				DrawFreeSpaceWalls(Geometry);
			}

			if (Actor->bDrawBand)
			{
				DrawBandWalls(Geometry);
			}

			if (Actor->bDrawStations)
			{
				DrawRouteAndStations(Geometry);
			}

			if (Actor->bDrawJunctions)
			{
				DrawJunctions(Geometry);
			}

			if (Actor->bDrawRejectedCorridors)
			{
				for (const TArray<NavNodeRef>& Corridor : Geometry.RejectedCorridors)
				{
					DrawPolyOutlines(Corridor, FColor::Red, CorridorThickness, RouteOffsetScale);
				}
			}
		}

	private:
		static constexpr float ArcThickness = 3.f;
		static constexpr float CorridorThickness = 1.5f;
		static constexpr float FreeSpaceThickness = 1.f;
		static constexpr float WallThickness = 2.5f;
		static constexpr float RouteThickness = 1.f;
		static constexpr float StationThickness = 2.f;
		static constexpr double JunctionArrowLengthUU = 30.;
		static constexpr float NavMeshPathDashSizeUU = 20.f;
		/** Layers above PathOffset, lowest first: free space, corridor, route (stations, junctions, rejected corridors), paths. */
		static constexpr double FreeSpaceOffsetScale = 0.5;
		static constexpr double CorridorOffsetScale = 1.;
		static constexpr double RouteOffsetScale = 1.5;
		static constexpr double ArcOffsetScale = 2.;
		static inline const FColor NavMeshPathColor = FColor(255, 200, 0);
		static inline const FColor CorridorColor = FColor(80, 160, 255);
		static inline const FColor FreeSpaceColor = FColor(60, 200, 60);
		static inline const FColor WallColor = FColor(0, 110, 0);
		static inline const FColor BandColor = FColor(190, 0, 190);
		static inline const FColor RouteColor = FColor(128, 128, 128);
		static inline const FColor SampledJunctionColor = FColor(200, 200, 200);

		/**
		 * Returns the nearest point, on a navmesh polygon the path's filter accepts, within the actor's querying extent of the planar point at
		 * the actor's height, else that point: the plan's geometry has no height of its own, so a part of it farther above or below the actor
		 * than the extent draws at the actor's height.
		 */
		FVector ProjectOntoNavMesh(const FVector2D& Point, const double OffsetScale) const
		{
			const FVector Guess(Point, ReferenceLocation.Z);
			FNavLocation OnNavMesh;
			const bool bOnNavMesh = NavMesh != nullptr && NavMesh->ProjectPoint(Guess, OnNavMesh, ProjectionExtent, Filter);
			const FVector Lifted = bOnNavMesh ? OnNavMesh.Location : Guess;
			return Lifted + Offset * OffsetScale;
		}

		/** Draws the engine's string-pulled points dashed, on the arcs' layer, so the two paths read as one pair. */
		void DrawNavMeshPath(const TConstArrayView<FNavPathPoint> Points)
		{
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				const FVector From = Points[Index - 1].Location + Offset * ArcOffsetScale;
				const FVector To = Points[Index].Location + Offset * ArcOffsetScale;
				Proxy.DashedLines.Add(FDebugRenderSceneProxy::FDashedLine(From, To, NavMeshPathColor, NavMeshPathDashSizeUU));
			}
		}

		void DrawArcPath(const FArcNavMeshPath& Path)
		{
			const TArray<FNavPathPoint>& Points = Path.GetPathPoints();
			const TConstArrayView<int32> PrimitiveIndices = Path.GetPrimitiveIndexPerPathPoint();
			const TConstArrayView<UE::NavDrivablePath::FArcPath::FPrimitive> Primitives = Path.GetPlanResult().ArcPath.Primitives;
			// A caller that edited the points after the plan leaves them out of step with the primitive indices, as DebugDraw checks too.
			if (PrimitiveIndices.Num() != Points.Num())
			{
				return;
			}

			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				const FColor Color = FArcNavMeshPath::GetPrimitiveDebugColor(Primitives[PrimitiveIndices[Index]].Type, FColor::White);
				const FVector From = Points[Index - 1].Location + Offset * ArcOffsetScale;
				const FVector To = Points[Index].Location + Offset * ArcOffsetScale;
				Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(From, To, Color, ArcThickness));
			}
		}

		/** Draws one arrow from each end of the path along the direction the plan was asked for there, on the arcs' layer, as DebugDraw does. */
		void DrawStartAndGoalDirections(const FArcNavMeshPath& Path)
		{
			// A failed search leaves LastPath set with no points.
			const TArray<FNavPathPoint>& Points = Path.GetPathPoints();
			if (Points.IsEmpty())
			{
				return;
			}

			DrawArrowLines(FArcNavMeshPath::GetDirectionArrowLines(Points[0].Location + Offset * ArcOffsetScale, Path.GetStartDirection()));
			DrawArrowLines(FArcNavMeshPath::GetDirectionArrowLines(Points.Last().Location + Offset * ArcOffsetScale, Path.GetGoalDirection()));
		}

		void DrawArrowLines(const FArcNavMeshPath::FDirectionArrowLines& Lines)
		{
			for (const FArcNavMeshPath::FDirectionArrowLine& Line : Lines)
			{
				Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(Line.Start, Line.End, FArcNavMeshPath::DirectionArrowColor, ArcThickness));
			}
		}

		void DrawPolyOutlines(const TConstArrayView<NavNodeRef> Polys, const FColor Color, const float Thickness, const double OffsetScale)
		{
#if WITH_RECAST
			if (NavMesh == nullptr)
			{
				return;
			}

			TArray<FVector> Vertices;
			for (const NavNodeRef PolyRef : Polys)
			{
				Vertices.Reset();
				if (!NavMesh->GetPolyVerts(PolyRef, Vertices))
				{
					continue;
				}

				for (int32 Index = 0; Index < Vertices.Num(); ++Index)
				{
					const FVector& A = Vertices[Index];
					const FVector& B = Vertices[(Index + 1) % Vertices.Num()];
					Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(A + Offset * OffsetScale, B + Offset * OffsetScale, Color, Thickness));
				}
			}
#endif // WITH_RECAST
		}

		void DrawFreeSpaceWalls(const FPlanDebugGeometry& Geometry)
		{
			for (const UE::NavDrivablePath::FWall& Wall : Geometry.FreeSpaceWalls)
			{
				const FVector Start = ProjectOntoNavMesh(Wall.Start, FreeSpaceOffsetScale);
				const FVector End = ProjectOntoNavMesh(Wall.End, FreeSpaceOffsetScale);
				Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(Start, End, WallColor, WallThickness));
			}
		}

		void DrawBandWalls(const FPlanDebugGeometry& Geometry)
		{
			for (const UE::NavDrivablePath::FWall& Piece : Geometry.BandWalls)
			{
				const FVector Start = ProjectOntoNavMesh(Piece.Start, RouteOffsetScale);
				const FVector End = ProjectOntoNavMesh(Piece.End, RouteOffsetScale);
				Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(Start, End, BandColor, WallThickness));
			}
		}

		void DrawRouteAndStations(const FPlanDebugGeometry& Geometry)
		{
			for (int32 Index = 1; Index < Geometry.Route.Num(); ++Index)
			{
				const FVector From = ProjectOntoNavMesh(Geometry.Route[Index - 1], RouteOffsetScale);
				const FVector To = ProjectOntoNavMesh(Geometry.Route[Index], RouteOffsetScale);
				Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(From, To, RouteColor, RouteThickness));
			}

			for (const UE::NavDrivablePath::FStationCrossSection& Station : Geometry.Stations)
			{
				const FVector Left = ProjectOntoNavMesh(Station.Left, RouteOffsetScale);
				const FVector Right = ProjectOntoNavMesh(Station.Right, RouteOffsetScale);
				Proxy.Lines.Add(FDebugRenderSceneProxy::FDebugLine(Left, Right, FColorList::Orange, StationThickness));
			}
		}

		void DrawJunctions(const FPlanDebugGeometry& Geometry)
		{
			for (const UE::NavDrivablePath::FDirectedLocation2D& Junction : Geometry.SampledJunctions)
			{
				const FVector Start = ProjectOntoNavMesh(Junction.Location, RouteOffsetScale);
				const FVector End = Start + FVector(Junction.GetDirection() * JunctionArrowLengthUU, 0.);
				Proxy.ArrowLines.Add(FDebugRenderSceneProxy::FArrowLine(Start, End, SampledJunctionColor));
			}

			for (const UE::NavDrivablePath::FDirectedLocation2D& Junction : Geometry.Junctions)
			{
				const FVector Start = ProjectOntoNavMesh(Junction.Location, ArcOffsetScale);
				const FVector End = Start + FVector(Junction.GetDirection() * JunctionArrowLengthUU, 0.);
				Proxy.ArrowLines.Add(FDebugRenderSceneProxy::FArrowLine(Start, End, FColor::Yellow));
			}
		}

		const ANavDrivablePathTestingActor* const Actor;
		FArcNavMeshPathSceneProxy& Proxy;
		const ARecastNavMesh* const NavMesh;
		/** The path's query filter, so the plan geometry is projected onto the polygons the path could use; null means the navmesh's default. */
		const FSharedConstNavQueryFilter Filter;
		const FVector ReferenceLocation;
		const FVector ProjectionExtent;
		const FVector Offset;
	};

	const FColor CardPlannedColor(88, 224, 122);
	const FColor CardFailedColor(255, 107, 107);
	const FColor CardCorridorTextColor(138, 138, 138);
	const FColor CardLabelColor(159, 179, 200);
	const FLinearColor CardBackdropColor(0.f, 0.f, 0.f, 0.62f);
	/** Screen pixels from the anchor's projection to the card's bottom-left corner. */
	constexpr float CardAnchorOffsetXPixels = 24.f;
	constexpr float CardAnchorOffsetYPixels = 8.f;
	constexpr float CardPaddingPixels = 6.f;
	constexpr float CardColumnGapPixels = 10.f;

	/**
	 * Returns the card label of the attempt that produced the result: its free space and lattice, or the corner arcs. The wording is
	 * the card's own, not the enumerator name LexToString returns, so the map lives here.
	 */
	const TCHAR* GetStageLabel(const ENavDrivablePathPlanStage Stage)
	{
		switch (Stage)
		{
		case ENavDrivablePathPlanStage::CornerArcs:
			return TEXT("Corner arcs");
		case ENavDrivablePathPlanStage::SparseLatticeOnBand:
			return TEXT("Band, sparse lattice");
		case ENavDrivablePathPlanStage::LatticeOnBand:
			return TEXT("Band, dense lattice");
		case ENavDrivablePathPlanStage::SparseLatticeOnPolygons:
			return TEXT("Polygons, sparse lattice");
		case ENavDrivablePathPlanStage::LatticeOnPolygons:
			return TEXT("Polygons, dense lattice");
		case ENavDrivablePathPlanStage::None:
		default:
			break;
		}

		return TEXT("none");
	}

	/** Returns the smallest radius over the arcs of Path; unset when Path is straights only. */
	TOptional<double> GetMinArcRadius(const FArcPath& Path)
	{
		TOptional<double> MinRadius;
		for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
		{
			if (Primitive.Type != EArcPathPrimitive::Straight && (!MinRadius.IsSet() || Primitive.Radius < MinRadius.GetValue()))
			{
				MinRadius = Primitive.Radius;
			}
		}

		return MinRadius;
	}

	/** Returns the card of the actor's last plan; unset for a null actor, one that hides it or has no FArcNavMeshPath, or a plan that has not run. */
	TOptional<FPlanCard> BuildPlanCard(const ANavDrivablePathTestingActor* const Actor)
	{
		if (Actor == nullptr || !Actor->bDrawPlanCard)
		{
			return TOptional<FPlanCard>();
		}

		const FArcNavMeshPath* const Path = Actor->LastPath.IsValid() ? Actor->LastPath->CastPath<FArcNavMeshPath>() : nullptr;
		if (Path == nullptr || Path->IsArcPlanPending())
		{
			return TOptional<FPlanCard>();
		}

		const FNavDrivablePathPlanStats& Stats = Actor->PlanStats;
		const bool bPlanned = Path->HasArcPath();
		FPlanCard Card;
		Card.AnchorLocation = Actor->GetActorLocation();
		Card.Result = bPlanned ? TEXT("PLANNED") : TEXT("FAILED");
		Card.ResultColor = bPlanned ? CardPlannedColor : CardFailedColor;
		// A corridor whose free space could not be built clears the per-attempt counters but counts as a build, so the counters stay empty
		// only when PlanArcPath returned before the planner ran or FPlanner::Plan refused its input. A plan that failed at the lift onto
		// the navmesh, after its attempt planned, keeps the attempt's Stage.
		const bool bAnyAttemptRan = Stats.Stage != ENavDrivablePathPlanStage::None || Stats.NumCorridorFreeSpaceBuilds > 0 || Stats.NumRetries > 0
			|| Stats.NumCornerRejections > 0 || Stats.NumFailedAttemptSolves > 0;
		if (!bPlanned && !bAnyAttemptRan)
		{
			Card.Corridor = TEXT("no attempt ran");
		}
		else if (!bPlanned)
		{
			// A retry whose corridor got no straight path counts in NumRetries without a free space of its own.
			const int32 NumCorridors = Stats.NumCorridorFreeSpaceBuilds;
			Card.Corridor = FString::Printf(TEXT("%d %s tried"), NumCorridors, NumCorridors == 1 ? TEXT("corridor") : TEXT("corridors"));
		}
		else if (Stats.NumRetries == 0)
		{
			Card.Corridor = TEXT("corridor 1");
		}
		else
		{
			Card.Corridor = FString::Printf(TEXT("retry %d of %d"), Stats.NumRetries, Actor->PlanParams.MaxRetries);
		}

		FString MinRadius = TEXT("-");
		if (bPlanned)
		{
			const TOptional<double> Radius = GetMinArcRadius(Path->GetPlanResult().ArcPath);
			MinRadius = Radius.IsSet() ? FString::Printf(TEXT("%.0f uu"), Radius.GetValue()) : FString(TEXT("none (straight)"));
		}

		Card.Rows.Emplace(TEXT("Stage"), GetStageLabel(Stats.Stage));
		Card.Rows.Emplace(TEXT("Path min radius"), MoveTemp(MinRadius));
		Card.Rows.Emplace(TEXT("Length"), bPlanned ? FString::Printf(TEXT("%.0f uu"), Stats.PathLength) : FString(TEXT("-")));
		Card.Rows.Emplace(TEXT("Plan time"), FString::Printf(TEXT("%.2f ms"), Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond));
		return Card;
	}

	void FPlanCardDrawDelegateHelper::DrawDebugLabels(UCanvas* const Canvas, APlayerController* const PlayerController)
	{
		FDebugDrawDelegateHelper::DrawDebugLabels(Canvas, PlayerController);
		const FSceneView* const View = Canvas->SceneView;
		const UPrimitiveComponent* const OwningComponent = Component.Get();
		if (!Card.IsSet() || View == nullptr || OwningComponent == nullptr || !View->ViewFrustum.IntersectPoint(Card->AnchorLocation))
		{
			return;
		}

		// The proxy is hidden per view through these sets (the visibility pass in SceneVisibility.cpp) and by the editor's layer visibility
		// (FPrimitiveSceneProxy::IsShown); the label delegate runs for every view.
		const FPrimitiveComponentId ComponentId = OwningComponent->GetPrimitiveSceneId();
		bool bHiddenInView = View->HiddenPrimitives.Contains(ComponentId)
			|| (View->ShowOnlyPrimitives.IsSet() && !View->ShowOnlyPrimitives->Contains(ComponentId));
		// A view without the Editor show flag, the editor's Game View included, draws the proxy only when the component is visible and its
		// actor is not hidden (the proxy's DrawInGame); the testing actor is hidden unless bShouldBeVisibleInGame. That Game View also
		// asks for the editor visibility (DrawInEditor).
		const AActor* const Owner = OwningComponent->GetOwner();
		bHiddenInView |= !View->Family->EngineShowFlags.As<FEditorShowFlags>().Editor && (!OwningComponent->IsVisible() || Owner == nullptr || Owner->IsHidden());
		// A collision view draws only primitives with collision (IsShown's bCollisionEnabled test); this component has none.
		const bool bCollisionView = View->Family->EngineShowFlags.As<FViewModeShowFlags>().CollisionVisibility || View->Family->EngineShowFlags.As<FViewModeShowFlags>().CollisionPawn;
		bHiddenInView |= bCollisionView && !OwningComponent->IsCollisionEnabled();
#if WITH_EDITOR
		// The Game show flag hides the proxy of an editor-only owner (IsShown's DrawInAnyEditMode), as the testing actor is.
		bHiddenInView |= View->Family->EngineShowFlags.As<FEditorShowFlags>().Game && Owner != nullptr && Owner->IsEditorOnly();
		bHiddenInView |= !View->bIsGameView && View->Family->EngineShowFlags.As<FEditorShowFlags>().Game
			&& (!OwningComponent->IsVisibleInEditor() || Owner == nullptr || Owner->IsHiddenEd());
		bHiddenInView |= (OwningComponent->GetHiddenEditorViews() & View->EditorViewBitflag) != 0;
#endif // WITH_EDITOR
		if (bHiddenInView)
		{
			return;
		}

		const UFont* const Font = GEngine->GetSmallFont();
		float ResultWidth = 0.f;
		float CorridorWidth = 0.f;
		float LabelWidth = 0.f;
		float ValueWidth = 0.f;
		float LineHeight = 0.f;
		float Height = 0.f;
		Canvas->TextSize(Font, Card->Result, ResultWidth, LineHeight);
		Canvas->TextSize(Font, Card->Corridor, CorridorWidth, Height);
		for (const TPair<FString, FString>& Row : Card->Rows)
		{
			float Width = 0.f;
			Canvas->TextSize(Font, Row.Key, Width, Height);
			LabelWidth = FMath::Max(LabelWidth, Width);
			Canvas->TextSize(Font, Row.Value, Width, Height);
			ValueWidth = FMath::Max(ValueWidth, Width);
		}

		const float ContentWidth = FMath::Max(ResultWidth + CardColumnGapPixels + CorridorWidth, LabelWidth + CardColumnGapPixels + ValueWidth);
		const float CardWidth = ContentWidth + 2.f * CardPaddingPixels;
		const float CardHeight = LineHeight * static_cast<float>(1 + Card->Rows.Num()) + 2.f * CardPaddingPixels;
		// This projection matches the engine's labels and accounts for the DPI scale and a constrained view rectangle.
		const FVector3f Projected = UE::DebugDrawHelper::GetScaleAdjustedScreenLocation(Canvas, Card->AnchorLocation);
		// Kept on the canvas: an anchor near the top or the right edge would otherwise put the card past it.
		const float Left = FMath::Clamp(Projected.X + CardAnchorOffsetXPixels, 0.f, FMath::Max(Canvas->ClipX - CardWidth, 0.f));
		const float Top = FMath::Clamp(Projected.Y - CardAnchorOffsetYPixels - CardHeight, 0.f, FMath::Max(Canvas->ClipY - CardHeight, 0.f));
		// DrawText adds the canvas origin itself; an item drawn directly does not.
		FCanvasTileItem Backdrop(FVector2D(Left + Canvas->OrgX, Top + Canvas->OrgY), FVector2D(CardWidth, CardHeight), CardBackdropColor);
		Backdrop.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Backdrop);

		// Unclipped text wraps at the canvas edge onto lines the backdrop and the row spacing do not reserve; clipped text stays on its row.
		constexpr bool bClipText = true;
		const FFontRenderInfo ClippedText = Canvas->CreateFontRenderInfo(bClipText);
		constexpr float TextScale = 1.f;
		const FColor OldDrawColor = Canvas->DrawColor;
		const float LabelX = Left + CardPaddingPixels;
		float Y = Top + CardPaddingPixels;
		Canvas->SetDrawColor(Card->ResultColor);
		Canvas->DrawText(Font, Card->Result, LabelX, Y, TextScale, TextScale, ClippedText);
		Canvas->SetDrawColor(CardCorridorTextColor);
		Canvas->DrawText(Font, Card->Corridor, LabelX + ResultWidth + CardColumnGapPixels, Y, TextScale, TextScale, ClippedText);
		for (const TPair<FString, FString>& Row : Card->Rows)
		{
			Y += LineHeight;
			Canvas->SetDrawColor(CardLabelColor);
			Canvas->DrawText(Font, Row.Key, LabelX, Y, TextScale, TextScale, ClippedText);
			Canvas->SetDrawColor(FColor::White);
			Canvas->DrawText(Font, Row.Value, LabelX + LabelWidth + CardColumnGapPixels, Y, TextScale, TextScale, ClippedText);
		}

		Canvas->SetDrawColor(OldDrawColor);
	}
} // namespace UE::NavDrivablePath::Private

FDebugRenderSceneProxy* UNavDrivablePathTestRenderingComponent::CreateDebugSceneProxy()
{
	using namespace UE::NavDrivablePath::Private;
	FArcNavMeshPathSceneProxy* const Proxy = new FArcNavMeshPathSceneProxy(this);
	const ANavDrivablePathTestingActor* const Actor = Cast<ANavDrivablePathTestingActor>(GetOwner());
	if (Actor != nullptr)
	{
		FArcPathDrawing Drawing(Actor, *Proxy);
		Drawing.DrawAll();
	}

	PlanCardDelegateHelper.SetCard(BuildPlanCard(Actor), this);
	return Proxy;
}

void UNavDrivablePathTestRenderingComponent::DestroyRenderState_Concurrent()
{
	Super::DestroyRenderState_Concurrent();
	// A hidden component gets its render state back without a proxy, while the base still registers the label delegate; the card
	// would otherwise outlive the drawing it belongs to. The base has unregistered the delegate by now, so nothing reads the card.
	PlanCardDelegateHelper.SetCard(TOptional<UE::NavDrivablePath::Private::FPlanCard>(), this);
}
#endif // UE_ENABLE_DEBUG_DRAWING
