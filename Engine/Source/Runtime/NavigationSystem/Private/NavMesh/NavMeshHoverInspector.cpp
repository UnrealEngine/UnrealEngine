// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMeshHoverInspector.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "BaseGeneratedNavLinksProxy.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "NavAreas/NavArea.h"
#include "NavigationOctree.h"
#include "NavigationSystem.h"
#include "NavLinkCustomInterface.h"
#include "NavLinkHostInterface.h"
#include "NavMesh/RecastNavMesh.h"
#include "SceneInterface.h"
#include "SceneView.h"

#if WITH_RECAST && UE_ENABLE_DEBUG_DRAWING

static float GNavMeshHoverLinkPickDistance = 12.f;
static FAutoConsoleVariableRef CVarNavMeshHoverLinkPickDistance(
	TEXT("ai.debug.nav.HoverLinkPickDistance")
	, GNavMeshHoverLinkPickDistance
	, TEXT("Distance in screen pixels from the mouse cursor within which a drawn nav link is hovered.")
	, ECVF_Default);

static float GNavMeshHoverTraceDistance = 50000.f;
static FAutoConsoleVariableRef CVarNavMeshHoverTraceDistance(
	TEXT("ai.debug.nav.HoverTraceDistance")
	, GNavMeshHoverTraceDistance
	, TEXT("World units the mouse ray is tested against the navmesh to find the hovered poly or nav link.")
	, ECVF_Default);

static float GNavMeshHoverLinkSourceGuessTolerance = 200.f;
static FAutoConsoleVariableRef CVarNavMeshHoverLinkSourceGuessTolerance(
	TEXT("ai.debug.nav.HoverLinkSourceGuessTolerance")
	, GNavMeshHoverLinkSourceGuessTolerance
	, TEXT("World units within which the closest link is shown as a guessed source of the hovered nav link.")
	, ECVF_Default);

namespace UE::Navigation::Private::NavMeshHover
{
	constexpr FColor HighlightColor(255, 255, 0);
	constexpr FColor ConnectedPolyColor(194, 170, 0);
	constexpr FColor LabelColor(120, 200, 255);
	constexpr FColor ValueColor(255, 255, 255);
	constexpr float HighlightLineThickness = 2.f;

	FString GetAreaText(const ARecastNavMesh* NavMesh, const int32 AreaID)
	{
		if (!NavMesh)
		{
			return FString();
		}

		const UClass* AreaClass = NavMesh->GetAreaClass(AreaID);
		if (!AreaClass)
		{
			return FString::Printf(TEXT("None (ID %d)"), AreaID);
		}
		const UNavArea* AreaCDO = Cast<UNavArea>(AreaClass->GetDefaultObject());
		return AreaCDO
			? FString::Printf(TEXT("%s (ID %d, flags 0x%04X)"), *AreaClass->GetName(), AreaID, AreaCDO->GetAreaFlags())
			: FString::Printf(TEXT("%s (ID %d)"), *AreaClass->GetName(), AreaID);
	}

	void EnsureElementModifiersGathered(UNavigationSystemV1* NavSys, const FNavigationOctreeElement& Element)
	{
		if (!NavSys)
		{
			return;
		}

		if (Element.Data->NeedAnyPendingLazyModifiersGathering() && !NavSys->IsNavigationBuildInProgress())
		{
			NavSys->DemandLazyDataGathering(*Element.Data);
		}
	}

	void GetActorAndComponent(const UObject* Object, const AActor*& OutActor, const UActorComponent*& OutComponent)
	{
		OutComponent = Cast<UActorComponent>(Object);
		OutActor = Cast<AActor>(Object);
		if (Object && !OutActor)
		{
			OutActor = Object->GetTypedOuter<AActor>();
		}
	}

	double GetDistanceToLinkEnd(const FVector& Point, const FVector& LinkEnd, const double SnapRadius = 0.)
	{
		const double HeightError = FMath::Abs(Point.Z - LinkEnd.Z);
		const double HorizontalError = FMath::Max(FVector::Dist2D(Point, LinkEnd) - SnapRadius, 0.);
		return FMath::Sqrt(FMath::Square(HorizontalError) + FMath::Square(HeightError));
	}

	double GetEndPointsError(const FVector& LinkLeft, const FVector& LinkRight, const FVector& Left, const FVector& Right, const double SnapRadius = 0.)
	{
		// The navmesh can store a link's ends swapped (reversed links, links owned by the other tile), so both orders are tried
		const double SameOrderError = FMath::Max(
			GetDistanceToLinkEnd(Left, LinkLeft, SnapRadius),
			GetDistanceToLinkEnd(Right, LinkRight, SnapRadius));
		const double SwappedOrderError = FMath::Max(
			GetDistanceToLinkEnd(Left, LinkRight, SnapRadius),
			GetDistanceToLinkEnd(Right, LinkLeft, SnapRadius));
		return FMath::Min(SameOrderError, SwappedOrderError);
	}

	FVector ProjectLinkEnd(const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const FVector& End)
	{
		if (!NavMesh)
		{
			return End;
		}

		FNavLocation Projected;
		return NavMesh->ProjectPoint(End, Projected, FVector(Link.Radius, Link.Radius, Link.Height)) ? Projected.Location : End;
	}

	double GetSnappedEndPointsError(const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const FVector& Left, const FVector& Right)
	{
		const double RawError = GetEndPointsError(Link.Left, Link.Right, Left, Right);
		if (!NavMesh)
		{
			return RawError;
		}

		// Detour only moves an end within the link's radius and snap height, so a candidate further away than that can't be this link
		const double MaxSnapOffsetSq = FVector2D(Link.Radius, Link.Height).SizeSquared();
		if (FMath::Square(RawError) > MaxSnapOffsetSq)
		{
			return RawError;
		}

		// Compare where Detour would have snapped the candidate's ends, ignoring sideways moves within the radius for cheapest area links
		const double SnapRadius = Link.bSnapToCheapestArea ? Link.Radius : 0.;
		const double SnappedError = GetEndPointsError(Link.Left, Link.Right, ProjectLinkEnd(NavMesh, Link, Left), ProjectLinkEnd(NavMesh, Link, Right), SnapRadius);
		return FMath::Min(RawError, SnappedError);
	}

	double GetElementLinksError(const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const FCompositeNavModifier& Modifiers)
	{
		if (!NavMesh)
		{
			return TNumericLimits<double>::Max();
		}

		double BestError = TNumericLimits<double>::Max();
		for (const FSimpleLinkNavModifier& LinkModifier : Modifiers.GetSimpleLinks())
		{
			for (const FNavigationLink& NavLink : LinkModifier.Links)
			{
				const FVector WorldLeft = LinkModifier.LocalToWorld.TransformPosition(NavLink.Left);
				const FVector WorldRight = LinkModifier.LocalToWorld.TransformPosition(NavLink.Right);
				BestError = FMath::Min(BestError, GetSnappedEndPointsError(NavMesh, Link, WorldLeft, WorldRight));
			}
		}
		for (const FCustomLinkNavModifier& CustomLinkModifier : Modifiers.GetCustomLinks())
		{
			if (UClass* LinkDefinitionClass = CustomLinkModifier.GetNavLinkClass().Get())
			{
				for (const FNavigationLink& NavLink : UNavLinkDefinition::GetLinksDefinition(LinkDefinitionClass))
				{
					const FVector WorldLeft = CustomLinkModifier.LocalToWorld.TransformPosition(NavLink.Left);
					const FVector WorldRight = CustomLinkModifier.LocalToWorld.TransformPosition(NavLink.Right);
					BestError = FMath::Min(BestError, GetSnappedEndPointsError(NavMesh, Link, WorldLeft, WorldRight));
				}
			}
		}
		return BestError;
	}

	double GetActorLinksError(const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const AActor* Actor, const UActorComponent*& OutComponent, const UObject*& OutOwner)
	{
		OutComponent = nullptr;
		OutOwner = nullptr;
		if (!NavMesh || !Actor)
		{
			return TNumericLimits<double>::Max();
		}

		const FTransform& ActorTransform = Actor->GetActorTransform();
		double BestError = TNumericLimits<double>::Max();

		if (const INavLinkHostInterface* LinkHost = Cast<const INavLinkHostInterface>(Actor))
		{
			TArray<FNavigationLink> PointLinks;
			TArray<FNavigationSegmentLink> UnusedSegmentLinks;
			LinkHost->GetNavigationLinksArray(PointLinks, UnusedSegmentLinks);
			for (const FNavigationLink& PointLink : PointLinks)
			{
				const FVector WorldLeft = ActorTransform.TransformPosition(PointLink.Left);
				const FVector WorldRight = ActorTransform.TransformPosition(PointLink.Right);
				BestError = FMath::Min(BestError, GetSnappedEndPointsError(NavMesh, Link, WorldLeft, WorldRight));
			}
		}

		for (const UActorComponent* Component : Actor->GetComponents())
		{
			const INavLinkCustomInterface* CustomLink = Cast<const INavLinkCustomInterface>(Component);
			if (!CustomLink)
			{
				continue;
			}

			FNavLinkGeometry LinkGeometry;
			CustomLink->GetLinkGeometry(LinkGeometry);
			if (LinkGeometry.SegmentEndPoints.IsSet())
			{
				continue;
			}

			const FVector WorldLeft = ActorTransform.TransformPosition(LinkGeometry.LeftPt);
			const FVector WorldRight = ActorTransform.TransformPosition(LinkGeometry.RightPt);
			const double ComponentError = GetSnappedEndPointsError(NavMesh, Link, WorldLeft, WorldRight);
			if (ComponentError < BestError)
			{
				BestError = ComponentError;
				OutComponent = Component;
				OutOwner = CustomLink->GetLinkOwner();
			}
		}
		return BestError;
	}

	bool ProjectLineToCanvas(const UCanvas* Canvas, const FVector& Start, const FVector& End, FVector2D& OutStart, FVector2D& OutEnd)
	{
		const FSceneView* View = Canvas ? Canvas->SceneView : nullptr;
		if (!View || !FNavMeshRenderingHelpers::LineInView(Start, End, View))
		{
			return false;
		}

		constexpr double MinDepth = 1.;
		const FMatrix& ViewProjection = View->ViewMatrices.GetWorldToClip();
		const double StartDepth = ViewProjection.TransformFVector4(FVector4(Start, 1.)).W;
		const double EndDepth = ViewProjection.TransformFVector4(FVector4(End, 1.)).W;
		if (StartDepth < MinDepth && EndDepth < MinDepth)
		{
			return false;
		}
		const FVector ClippedStart = StartDepth < MinDepth ? FMath::Lerp(Start, End, (MinDepth - StartDepth) / (EndDepth - StartDepth)) : Start;
		const FVector ClippedEnd = EndDepth < MinDepth ? FMath::Lerp(End, Start, (MinDepth - EndDepth) / (StartDepth - EndDepth)) : End;

		const FVector ScreenStart = Canvas->Project(ClippedStart);
		const FVector ScreenEnd = Canvas->Project(ClippedEnd);
		OutStart = FVector2D(ScreenStart.X, ScreenStart.Y);
		OutEnd = FVector2D(ScreenEnd.X, ScreenEnd.Y);
		return true;
	}

	void DrawHighlightLine(UCanvas* Canvas, const FVector& Start, const FVector& End, const FColor& Color)
	{
		if (!Canvas)
		{
			return;
		}

		FVector2D ScreenStart;
		FVector2D ScreenEnd;
		if (ProjectLineToCanvas(Canvas, Start, End, ScreenStart, ScreenEnd))
		{
			FCanvasLineItem LineItem(ScreenStart, ScreenEnd);
			LineItem.SetColor(FLinearColor(Color));
			LineItem.LineThickness = HighlightLineThickness;
			Canvas->DrawItem(LineItem);
		}
	}

	void DrawPolyOutline(UCanvas* Canvas, const TArray<FVector>& PolyVerts, const FVector& DrawOffset, const FColor& Color)
	{
		if (!Canvas)
		{
			return;
		}

		for (int32 Index = 0; Index < PolyVerts.Num(); ++Index)
		{
			DrawHighlightLine(Canvas, PolyVerts[Index] + DrawOffset, PolyVerts[(Index + 1) % PolyVerts.Num()] + DrawOffset, Color);
		}
	}
}

FNavMeshHoverInspector::FNavMeshHoverInspector(const ARecastNavMesh* NavMesh, FNavMeshSceneProxyData& ProxyData, const bool bInDrawHoveredPolyInfo, const bool bInDrawHoveredLinkInfo)
	: HoverLinks(MoveTemp(ProxyData.HoverLinks))
	, HoverNavMesh(NavMesh)
	, HoverDrawOffset(ProxyData.NavMeshDrawOffset)
	, bDrawHoveredPolyInfo(bInDrawHoveredPolyInfo)
	, bDrawHoveredLinkInfo(bInDrawHoveredLinkInfo)
{
}

void FNavMeshHoverInspector::Draw(UCanvas* Canvas) const
{
	const FSceneView* View = Canvas ? Canvas->SceneView : nullptr;
	if (!View || View->CursorPos.X < 0 || View->CursorPos.Y < 0)
	{
		return;
	}

	const FIntRect& ViewRect = View->UnscaledViewRect;
	if (ViewRect.Width() <= 0 || ViewRect.Height() <= 0)
	{
		return;
	}

	const ARecastNavMesh* NavMesh = HoverNavMesh.Get();
	if (!NavMesh)
	{
		return;
	}

	// Skip viewports of other worlds, such as PIE
	UWorld* World = NavMesh->GetWorld();
	const UWorld* CanvasWorld = (Canvas->Canvas && Canvas->Canvas->GetScene()) ? Canvas->Canvas->GetScene()->GetWorld() : nullptr;
	if (!World || CanvasWorld != World)
	{
		return;
	}

	const FVector2D CursorPos(View->CursorPos);
	const FVector2D CanvasCursorPos = (CursorPos - FVector2D(ViewRect.Min)) * FVector2D(Canvas->ClipX / static_cast<float>(ViewRect.Width()), Canvas->ClipY / static_cast<float>(ViewRect.Height()));

	double LinkDistance = UE_BIG_NUMBER;
	double PolyDistance = UE_BIG_NUMBER;
	const FNavMeshSceneProxyData::FHoverLink* HoveredLink = bDrawHoveredLinkInfo ? FindHoveredLink(Canvas, CanvasCursorPos, LinkDistance) : nullptr;
	const NavNodeRef HoveredPoly = bDrawHoveredPolyInfo ? FindHoveredPoly(NavMesh, *View, CursorPos, PolyDistance) : INVALID_NAVNODEREF;

	if (HoveredLink && (HoveredPoly == INVALID_NAVNODEREF || LinkDistance <= PolyDistance))
	{
		DrawLinkHoverInfo(Canvas, World, NavMesh, *HoveredLink, CanvasCursorPos);
	}
	else if (HoveredPoly != INVALID_NAVNODEREF)
	{
		DrawPolyHoverInfo(Canvas, NavMesh, HoveredPoly, CanvasCursorPos);
	}
}

const FNavMeshSceneProxyData::FHoverLink* FNavMeshHoverInspector::FindHoveredLink(const UCanvas* Canvas, const FVector2D& CanvasCursorPos, double& OutDistance) const
{
	const FSceneView* View = Canvas ? Canvas->SceneView : nullptr;
	if (!View)
	{
		return nullptr;
	}

	double BestLinkDistSq = FMath::Square(GNavMeshHoverLinkPickDistance * Canvas->ClipX / static_cast<float>(View->UnscaledViewRect.Width()));
	const FNavMeshSceneProxyData::FHoverLink* HoveredLink = nullptr;
	const FDebugRenderSceneProxy::FDebugLine* HoveredLine = nullptr;
	for (const FNavMeshSceneProxyData::FHoverLink& Link : HoverLinks)
	{
		for (const FDebugRenderSceneProxy::FDebugLine& Line : Link.Lines)
		{
			FVector2D CanvasLineStart;
			FVector2D CanvasLineEnd;
			if (!UE::Navigation::Private::NavMeshHover::ProjectLineToCanvas(Canvas, Line.Start, Line.End, CanvasLineStart, CanvasLineEnd))
			{
				continue;
			}
			const FVector2D ClosestOnSegment = FMath::ClosestPointOnSegment2D(CanvasCursorPos, CanvasLineStart, CanvasLineEnd);
			const double DistSq = FVector2D::DistSquared(CanvasCursorPos, ClosestOnSegment);
			if (DistSq < BestLinkDistSq)
			{
				BestLinkDistSq = DistSq;
				HoveredLink = &Link;
				HoveredLine = &Line;
			}
		}
	}

	if (HoveredLine)
	{
		FVector RayOrigin;
		FVector RayDirection;
		View->DeprojectFVector2D(FVector2D(View->CursorPos), RayOrigin, RayDirection);
		FVector PointOnRay;
		FVector PointOnLine;
		FMath::SegmentDistToSegmentSafe(RayOrigin, RayOrigin + RayDirection * GNavMeshHoverTraceDistance, HoveredLine->Start, HoveredLine->End, PointOnRay, PointOnLine);
		OutDistance = FVector::Dist(RayOrigin, PointOnLine);
	}

	return HoveredLink;
}

// @todo Only pick polys from drawn tiles, recorded at gather time
NavNodeRef FNavMeshHoverInspector::FindHoveredPoly(const ARecastNavMesh* NavMesh, const FSceneView& View, const FVector2D& CursorPos, double& OutDistance) const
{
	if (!NavMesh)
	{
		return INVALID_NAVNODEREF;
	}

	FVector RayOrigin;
	FVector RayDirection;
	View.DeprojectFVector2D(CursorPos, RayOrigin, RayDirection);
	const FVector RayEnd = RayOrigin + RayDirection * GNavMeshHoverTraceDistance;

	FVector2D TileSpaceStart;
	FVector2D TileSpaceEnd;
	if (!NavMesh->WorldToNavMeshTileSpace(RayOrigin, TileSpaceStart) || !NavMesh->WorldToNavMeshTileSpace(RayEnd, TileSpaceEnd))
	{
		return INVALID_NAVNODEREF;
	}

	// Walk every tile the ray crosses, from the camera outward, by stepping over the nearest tile border each time (Amanatides & Woo grid traversal)
	const FVector2D TileSpaceDelta = TileSpaceEnd - TileSpaceStart;
	FIntPoint Tile(FMath::FloorToInt32(TileSpaceStart.X), FMath::FloorToInt32(TileSpaceStart.Y));
	const FIntPoint EndTile(FMath::FloorToInt32(TileSpaceEnd.X), FMath::FloorToInt32(TileSpaceEnd.Y));
	const FIntPoint Step(TileSpaceDelta.X >= 0. ? 1 : -1, TileSpaceDelta.Y >= 0. ? 1 : -1);

	// Fraction of the ray to cross a whole tile, and to reach the first border, along each axis
	const FVector2D RayPerTile(
		TileSpaceDelta.X != 0. ? FMath::Abs(1. / TileSpaceDelta.X) : UE_BIG_NUMBER,
		TileSpaceDelta.Y != 0. ? FMath::Abs(1. / TileSpaceDelta.Y) : UE_BIG_NUMBER);
	FVector2D RayToNextBorder(
		(Step.X > 0 ? Tile.X + 1 - TileSpaceStart.X : TileSpaceStart.X - Tile.X) * RayPerTile.X,
		(Step.Y > 0 ? Tile.Y + 1 - TileSpaceStart.Y : TileSpaceStart.Y - Tile.Y) * RayPerTile.Y);

	NavNodeRef ClosestPoly = INVALID_NAVNODEREF;
	double ClosestHitDistanceSq = UE_BIG_NUMBER;
	TArray<FNavTileRef> TileRefs;
	TArray<FNavPoly> TilePolys;
	TArray<FVector> CandidateVerts;
	const int32 NumTiles = FMath::Abs(EndTile.X - Tile.X) + FMath::Abs(EndTile.Y - Tile.Y) + 1;
	for (int32 TileCount = 0; TileCount < NumTiles && ClosestPoly == INVALID_NAVNODEREF; ++TileCount)
	{
		TileRefs.Reset();
		NavMesh->GetNavMeshTilesAt(Tile.X, Tile.Y, TileRefs);
		for (const FNavTileRef TileRef : TileRefs)
		{
			TilePolys.Reset();
			NavMesh->GetPolysInTile(TileRef, TilePolys);
			for (const FNavPoly& Poly : TilePolys)
			{
				CandidateVerts.Reset();
				if (!NavMesh->GetPolyVerts(Poly.Ref, CandidateVerts) || CandidateVerts.Num() < 3)
				{
					continue;
				}

				const FVector FanOrigin = CandidateVerts[0] + HoverDrawOffset;
				for (int32 VertIndex = 1; VertIndex + 1 < CandidateVerts.Num(); ++VertIndex)
				{
					const FVector TriangleB = CandidateVerts[VertIndex] + HoverDrawOffset;
					const FVector TriangleC = CandidateVerts[VertIndex + 1] + HoverDrawOffset;
					FVector HitPoint;
					FVector HitNormal;
					const bool bHit = FMath::SegmentTriangleIntersection(RayOrigin, RayEnd, FanOrigin, TriangleB, TriangleC, HitPoint, HitNormal);
					if (bHit)
					{
						const double HitDistanceSq = FVector::DistSquared(RayOrigin, HitPoint);
						if (HitDistanceSq < ClosestHitDistanceSq)
						{
							ClosestHitDistanceSq = HitDistanceSq;
							ClosestPoly = Poly.Ref;
						}
						break;
					}
				}
			}
		}

		if (RayToNextBorder.X < RayToNextBorder.Y)
		{
			Tile.X += Step.X;
			RayToNextBorder.X += RayPerTile.X;
		}
		else
		{
			Tile.Y += Step.Y;
			RayToNextBorder.Y += RayPerTile.Y;
		}
	}

	OutDistance = FMath::Sqrt(ClosestHitDistanceSq);
	return ClosestPoly;
}

void FNavMeshHoverInspector::DrawLinkHoverInfo(UCanvas* Canvas, UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const FVector2D& CursorPos) const
{
	if (!Canvas || !World || !NavMesh)
	{
		return;
	}

	if (!CachedLinkHover.IsSet() || !CachedLinkHover->Matches(Link))
	{
		FLinkHoverCache& Cache = CachedLinkHover.Emplace(Link);
		GatherLinkHoverInfo(World, NavMesh, Link, Cache.Info);
	}
	const FHoverInfo& Info = CachedLinkHover->Info;

	for (const TArray<FVector>& PolyVerts : Info.PolyOutlines)
	{
		UE::Navigation::Private::NavMeshHover::DrawPolyOutline(Canvas, PolyVerts, HoverDrawOffset, UE::Navigation::Private::NavMeshHover::ConnectedPolyColor);
	}

	for (const FDebugRenderSceneProxy::FDebugLine& Line : Link.Lines)
	{
		UE::Navigation::Private::NavMeshHover::DrawHighlightLine(Canvas, Line.Start, Line.End, UE::Navigation::Private::NavMeshHover::HighlightColor);
	}

	DrawInfoPanel(Canvas, CursorPos, Info.Lines);
}

void FNavMeshHoverInspector::GatherLinkHoverInfo(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FHoverInfo& OutInfo) const
{
	if (!World || !NavMesh)
	{
		return;
	}

	if (NavMesh->bDrawHoveredLinkConnectedPolys)
	{
		const FVector EndPolyExtent(Link.Radius, Link.Radius, Link.Height);
		const FVector LinkEnds[] = { Link.Left, Link.Right };
		for (const FVector& LinkEnd : LinkEnds)
		{
			const NavNodeRef EndPoly = NavMesh->FindNearestPoly(LinkEnd, EndPolyExtent);
			if (EndPoly != INVALID_NAVNODEREF)
			{
				NavMesh->GetPolyVerts(EndPoly, OutInfo.PolyOutlines.AddDefaulted_GetRef());
			}
		}
	}

	FLinkSourceInfo Source;
	FindLinkSource(World, NavMesh, Link, Source);

	TArray<FHoverLine>& Lines = OutInfo.Lines;
	if (Link.NavLinkId.IsValid())
	{
		Lines.Emplace(TEXT("NavLink"), FString::Printf(TEXT("%llu"), static_cast<uint64>(Link.NavLinkId.GetId())));
	}
	else
	{
		Lines.Emplace(TEXT("NavLink"), TEXT("(invalid ID)"));
	}

	Lines.Emplace(TEXT("Area"), UE::Navigation::Private::NavMeshHover::GetAreaText(NavMesh, Link.AreaID));
	Lines.Emplace(TEXT("Left"), Link.Left.ToCompactString());
	Lines.Emplace(TEXT("Right"), Link.Right.ToCompactString());
	Lines.Emplace(TEXT("Distance"), FString::Printf(TEXT("H: %.1f, V: %+.1f"), FVector::Dist2D(Link.Left, Link.Right), Link.Right.Z - Link.Left.Z));

	switch (Source.Kind)
	{
	case ELinkSourceKind::Generated:
		Lines.Emplace(TEXT("Source"), TEXT("Generated"));
		if (const FNavLinkGenerationJumpConfig* JumpConfig = Source.JumpConfig)
		{
			const UBaseGeneratedNavLinksProxy* LinkProxy = JumpConfig->LinkProxy;
			const UClass* ProxyClass = LinkProxy ? LinkProxy->GetClass() : JumpConfig->LinkProxyClass.Get();
			Lines.Emplace(TEXT("  Jump config"), JumpConfig->Name.IsNone() ? FString(TEXT("(unnamed)")) : JumpConfig->Name.ToString());
			Lines.Emplace(TEXT("  Proxy"), ProxyClass ? ProxyClass->GetName() : FString(TEXT("none (jump config has no proxy class)")));
		}
		else
		{
			Lines.Emplace(TEXT("  Jump config"), Link.NavLinkId.IsValid() ? TEXT("not found (no matching ID)") : TEXT("unknown (jump config has no proxy, so no ID)"));
		}
		break;
	case ELinkSourceKind::Actor:
	{
		Lines.Emplace(TEXT("Source"), Source.HasExactMatch() ? FString(TEXT("Actor")) : FString::Printf(TEXT("Actor (guess: closest link is %.0f uu off)"), Source.MatchError));
		Lines.Emplace(TEXT("  Actor"), Source.Actor->GetActorNameOrLabel());
		if (Source.Component)
		{
			Lines.Emplace(TEXT("  Component"), Source.Component->GetName());
		}

		const bool bOwnerMismatch = Source.ReportedOwner != Source.Actor && Source.ReportedOwner != Source.Component;
		if ((Source.ReportedOwner && bOwnerMismatch) || !Source.HasExactMatch())
		{
			FString OwnerText = TEXT("null");
			if (Source.ReportedOwner)
			{
				const AActor* OwnerActor = Cast<AActor>(Source.ReportedOwner);
				OwnerText = OwnerActor ? OwnerActor->GetActorNameOrLabel() : Source.ReportedOwner->GetName();
			}
			Lines.Emplace(TEXT("  Owner"), OwnerText);
		}
		break;
	}
	default:
		Lines.Emplace(TEXT("Source"), TEXT("Unknown"));
		break;
	}
}

void FNavMeshHoverInspector::FindLinkSource(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& OutSource) const
{
	if (!World || !NavMesh)
	{
		return;
	}

	const bool bHasLinkId = Link.NavLinkId.IsValid();

	// Generated links carry the ID of the jump config proxy that generated them
	if (Link.bIsGenerated)
	{
		FindJumpConfigLinkSource(NavMesh, Link.NavLinkId, OutSource);
		OutSource.Kind = ELinkSourceKind::Generated;
		return;
	}

	// Custom links are registered with the navigation system under their ID
	if (bHasLinkId)
	{
		FindCustomLinkSource(World, Link.NavLinkId, OutSource);
	}

	// Otherwise, look for the actor whose links match the link ends
	if (!OutSource.Actor)
	{
		FindMatchingLinkSource(World, NavMesh, Link, OutSource);
	}

	// Without an actor, the source stays unknown
	if (OutSource.Actor)
	{
		OutSource.Kind = ELinkSourceKind::Actor;
	}
}

void FNavMeshHoverInspector::FindJumpConfigLinkSource(const ARecastNavMesh* NavMesh, const FNavLinkId LinkId, FLinkSourceInfo& OutSource)
{
	if (!NavMesh || !LinkId.IsValid())
	{
		return;
	}

	for (const FNavLinkGenerationJumpConfig& JumpConfig : NavMesh->GetNavLinkJumpConfigs())
	{
		if (JumpConfig.LinkProxyId == LinkId)
		{
			OutSource.JumpConfig = &JumpConfig;
			return;
		}
	}
}

void FNavMeshHoverInspector::FindCustomLinkSource(UWorld* World, const FNavLinkId LinkId, FLinkSourceInfo& OutSource)
{
	if (!World)
	{
		return;
	}

	const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	const INavLinkCustomInterface* CustomLink = NavSys ? NavSys->GetCustomLink(LinkId) : nullptr;
	if (const UObject* OwnerObject = CustomLink ? CustomLink->GetLinkOwner() : nullptr)
	{
		OutSource.ReportedOwner = OwnerObject;
		UE::Navigation::Private::NavMeshHover::GetActorAndComponent(OwnerObject, OutSource.Actor, OutSource.Component);
	}
}

void FNavMeshHoverInspector::FindMatchingLinkSource(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& OutSource)
{
	if (!World || !NavMesh)
	{
		return;
	}

	const double GuessTolerance = GNavMeshHoverLinkSourceGuessTolerance;
	FLinkSourceInfo Match;
	Match.MatchError = GuessTolerance;
	TArray<TPair<const UActorComponent*, double>> LinkComponentCandidates;

	FindOctreeLinkMatch(World, NavMesh, Link, Match, LinkComponentCandidates);

	// Scanning every actor is slow, so it only runs without an exact octree match
	if (!Match.HasExactMatch())
	{
		FindActorLinkMatch(World, NavMesh, Link, Match);
	}

	if (!Match.Actor)
	{
		return;
	}

	// The matched actor's component can come from the nav octree when the actor scan found none
	if (!Match.Component)
	{
		double ClosestComponentError = GuessTolerance;
		for (const TPair<const UActorComponent*, double>& Candidate : LinkComponentCandidates)
		{
			if (Candidate.Key->GetOwner() == Match.Actor && Candidate.Value < ClosestComponentError)
			{
				ClosestComponentError = Candidate.Value;
				Match.Component = Candidate.Key;
			}
		}
	}

	OutSource.Actor = Match.Actor;
	OutSource.Component = Match.Component;
	OutSource.MatchError = Match.MatchError;

	// Only an exact match on a custom link reports an owner, otherwise the owner found earlier is kept
	if (Match.HasExactMatch() && Match.ReportedOwner)
	{
		OutSource.ReportedOwner = Match.ReportedOwner;
	}
}

void FNavMeshHoverInspector::FindOctreeLinkMatch(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& InOutMatch, TArray<TPair<const UActorComponent*, double>>& OutComponentCandidates)
{
	if (!World || !NavMesh)
	{
		return;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	const FNavigationOctree* NavOctree = NavSys ? NavSys->GetNavOctree() : nullptr;
	if (!NavOctree)
	{
		return;
	}

	const double GuessTolerance = GNavMeshHoverLinkSourceGuessTolerance;
	const FBox LinkBounds = FBox(FVector::Min(Link.Left, Link.Right), FVector::Max(Link.Left, Link.Right)).ExpandBy(GuessTolerance);

	NavOctree->FindElementsWithBoundsTest(FBoxCenterAndExtent(LinkBounds), [NavSys, GuessTolerance, NavMesh, &Link, &InOutMatch, &OutComponentCandidates](const FNavigationOctreeElement& Element)
	{
		MatchOctreeElementLinks(Element, NavSys, NavMesh, Link, GuessTolerance, InOutMatch, OutComponentCandidates);
	});
}

void FNavMeshHoverInspector::MatchOctreeElementLinks(const FNavigationOctreeElement& Element, UNavigationSystemV1* NavSys, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const double GuessTolerance, FLinkSourceInfo& InOutMatch, TArray<TPair<const UActorComponent*, double>>& OutComponentCandidates)
{
	const UObject* ElementObject = Element.Data->SourceElement->GetWeakUObject().Get();
	if (!NavSys || !NavMesh || !ElementObject)
	{
		return;
	}

	// Gathers lazy element data, which writes to the nav data
	UE::Navigation::Private::NavMeshHover::EnsureElementModifiersGathered(NavSys, Element);
	const double ElementError = UE::Navigation::Private::NavMeshHover::GetElementLinksError(NavMesh, Link, Element.Data->Modifiers);
	if (ElementError >= GuessTolerance)
	{
		return;
	}

	if (ElementError < InOutMatch.MatchError)
	{
		InOutMatch.MatchError = ElementError;
		UE::Navigation::Private::NavMeshHover::GetActorAndComponent(ElementObject, InOutMatch.Actor, InOutMatch.Component);
	}

	if (const UActorComponent* LinkComponent = Cast<UActorComponent>(ElementObject))
	{
		OutComponentCandidates.Emplace(LinkComponent, ElementError);
	}
}

void FNavMeshHoverInspector::FindActorLinkMatch(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& InOutMatch)
{
	if (!World || !NavMesh)
	{
		return;
	}

	for (TActorIterator<AActor> ActorIt(World); ActorIt && !InOutMatch.HasExactMatch(); ++ActorIt)
	{
		const AActor* Actor = *ActorIt;
		const UActorComponent* ActorComponent = nullptr;
		const UObject* ActorOwner = nullptr;
		const double ActorError = UE::Navigation::Private::NavMeshHover::GetActorLinksError(NavMesh, Link, Actor, ActorComponent, ActorOwner);
		if (ActorError < InOutMatch.MatchError)
		{
			InOutMatch.MatchError = ActorError;
			InOutMatch.Actor = Actor;
			InOutMatch.Component = ActorComponent;
			InOutMatch.ReportedOwner = ActorOwner;
		}
	}
}

void FNavMeshHoverInspector::DrawPolyHoverInfo(UCanvas* Canvas, const ARecastNavMesh* NavMesh, const NavNodeRef PolyRef, const FVector2D& CursorPos) const
{
	if (!Canvas || !NavMesh)
	{
		return;
	}

	FHoverInfo Info;
	if (!GatherPolyHoverInfo(NavMesh, PolyRef, Info))
	{
		return;
	}

	for (const TArray<FVector>& PolyVerts : Info.PolyOutlines)
	{
		UE::Navigation::Private::NavMeshHover::DrawPolyOutline(Canvas, PolyVerts, HoverDrawOffset, UE::Navigation::Private::NavMeshHover::HighlightColor);
	}
	DrawInfoPanel(Canvas, CursorPos, Info.Lines);
}

bool FNavMeshHoverInspector::GatherPolyHoverInfo(const ARecastNavMesh* NavMesh, const NavNodeRef PolyRef, FHoverInfo& OutInfo) const
{
	if (!NavMesh || PolyRef == INVALID_NAVNODEREF)
	{
		return false;
	}

	FVector Center = FVector::ZeroVector;
	NavMesh->GetPolyCenter(PolyRef, Center);
	NavMesh->GetPolyVerts(PolyRef, OutInfo.PolyOutlines.AddDefaulted_GetRef());

	uint32 PolyIndex = 0;
	uint32 TileIndex = 0;
	NavMesh->GetPolyTileIndex(PolyRef, PolyIndex, TileIndex);
	int32 TileX = 0;
	int32 TileY = 0;
	NavMesh->GetNavMeshTileXY(Center, TileX, TileY);
	uint16 PolyFlags = 0;
	uint16 AreaFlags = 0;
	NavMesh->GetPolyFlags(PolyRef, PolyFlags, AreaFlags);

	TArray<FHoverLine>& Lines = OutInfo.Lines;
	Lines.Emplace(TEXT("Poly"), FString::Printf(TEXT("0x%llX"), static_cast<uint64>(PolyRef)));
	Lines.Emplace(TEXT("Tile"), FString::Printf(TEXT("%d (%d, %d)"), static_cast<int32>(TileIndex), TileX, TileY));
	Lines.Emplace(TEXT("Poly index"), FString::Printf(TEXT("%u"), PolyIndex));
	Lines.Emplace(TEXT("Area"), UE::Navigation::Private::NavMeshHover::GetAreaText(NavMesh, static_cast<int32>(NavMesh->GetPolyAreaID(PolyRef))));
	if (PolyFlags != AreaFlags)
	{
		Lines.Emplace(TEXT("Flags"), FString::Printf(TEXT("0x%04X"), PolyFlags));
	}
	Lines.Emplace(TEXT("Center"), Center.ToCompactString());
	return true;
}

void FNavMeshHoverInspector::DrawInfoPanel(UCanvas* Canvas, const FVector2D& CursorPos, const TArray<FHoverLine>& Lines)
{
	if (!Canvas)
	{
		return;
	}

	const FColor OldDrawColor = Canvas->DrawColor;
	const UFont* Font = GEngine->GetSmallFont();
	const float LineHeight = Font->GetMaxCharHeight();
	const float SpaceWidth = static_cast<float>(Font->GetStringSize(TEXT(" ")));
	float PanelWidth = 0.f;
	for (const FHoverLine& Line : Lines)
	{
		const float LabelWidth = static_cast<float>(Font->GetStringSize(*(Line.Label + TEXT(":")))) + SpaceWidth;
		PanelWidth = FMath::Max(PanelWidth, LabelWidth + static_cast<float>(Font->GetStringSize(*Line.Value)));
	}
	const float PanelHeight = LineHeight * static_cast<float>(Lines.Num());
	constexpr float Margin = 4.f;
	constexpr float CursorOffset = 16.f;
	const float PanelX = FMath::Min(static_cast<float>(CursorPos.X) + CursorOffset, FMath::Max(0.f, Canvas->ClipX - PanelWidth - 2.f * Margin));
	const float PanelY = FMath::Min(static_cast<float>(CursorPos.Y) + CursorOffset, FMath::Max(0.f, Canvas->ClipY - PanelHeight - 2.f * Margin));

	FCanvasTileItem Background(FVector2D(PanelX, PanelY), FVector2D(PanelWidth + 2.f * Margin, PanelHeight + 2.f * Margin), FLinearColor(0.f, 0.f, 0.f, 0.75f));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Background);

	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FHoverLine& Line = Lines[Index];
		const float LineX = PanelX + Margin;
		const float LineY = PanelY + Margin + LineHeight * static_cast<float>(Index);
		const FString LabelText = Line.Label + TEXT(":");
		Canvas->SetDrawColor(UE::Navigation::Private::NavMeshHover::LabelColor);
		Canvas->DrawText(Font, LabelText, LineX, LineY);
		Canvas->SetDrawColor(UE::Navigation::Private::NavMeshHover::ValueColor);
		Canvas->DrawText(Font, Line.Value, LineX + static_cast<float>(Font->GetStringSize(*LabelText)) + SpaceWidth, LineY);
	}
	Canvas->SetDrawColor(OldDrawColor);
}

#endif // WITH_RECAST && UE_ENABLE_DEBUG_DRAWING
