// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavMesh/NavMeshRenderingComponent.h"
#include "Misc/Optional.h"

#if WITH_RECAST && UE_ENABLE_DEBUG_DRAWING

class AActor;
class ARecastNavMesh;
class FSceneView;
class UActorComponent;
class UCanvas;
class UNavigationSystemV1;
class UWorld;
struct FNavigationOctreeElement;
struct FNavLinkGenerationJumpConfig;

namespace FNavMeshRenderingHelpers
{
	/** Returns whether the line is within the navmesh draw distance and the view frustum, defined in NavMeshRenderingComponent.cpp */
	bool LineInView(const FVector& Start, const FVector& End, const FSceneView* View);
}

/** Highlights the poly or nav link under the mouse cursor and draws an info panel about it */
class FNavMeshHoverInspector
{
public:
	/** Takes the hover data out of the gathered proxy data, so the scene proxy doesn't keep a copy */
	FNavMeshHoverInspector(const ARecastNavMesh* NavMesh, FNavMeshSceneProxyData& ProxyData, const bool bInDrawHoveredPolyInfo, const bool bInDrawHoveredLinkInfo);

	/** Draws the highlight and info panel of the poly or nav link under the mouse cursor */
	void Draw(UCanvas* Canvas) const;

private:
	struct FHoverLine
	{
		FString Label;
		FString Value;

		FHoverLine(const FString& InLabel, const FString& InValue)
			: Label(InLabel)
			, Value(InValue)
		{
		}
	};

	struct FHoverInfo
	{
		TArray<FHoverLine> Lines;
		TArray<TArray<FVector>> PolyOutlines;
	};

	struct FLinkHoverCache
	{
		explicit FLinkHoverCache(const FNavMeshSceneProxyData::FHoverLink& Link)
			: NavLinkId(Link.NavLinkId)
			, Left(Link.Left)
			, Right(Link.Right)
		{
		}

		bool Matches(const FNavMeshSceneProxyData::FHoverLink& Link) const
		{
			return NavLinkId == Link.NavLinkId && Left == Link.Left && Right == Link.Right;
		}

		FNavLinkId NavLinkId;
		FVector Left;
		FVector Right;
		FHoverInfo Info;
	};

	enum class ELinkSourceKind : uint8
	{
		Unknown,
		Generated,
		Actor
	};

	struct FLinkSourceInfo
	{
		const AActor* Actor = nullptr;
		const UActorComponent* Component = nullptr;
		const UObject* ReportedOwner = nullptr;
		const FNavLinkGenerationJumpConfig* JumpConfig = nullptr;
		double MatchError = 0.;
		ELinkSourceKind Kind = ELinkSourceKind::Unknown;

		bool HasExactMatch() const
		{
			return Actor && MatchError <= UE_DOUBLE_THRESH_POINTS_ARE_NEAR;
		}
	};

	/** Returns the drawn nav link under the cursor or null, and its distance from the camera */
	const FNavMeshSceneProxyData::FHoverLink* FindHoveredLink(const UCanvas* Canvas, const FVector2D& CanvasCursorPos, double& OutDistance) const;

	/** Returns the poly hit by the mouse ray closest to the camera or INVALID_NAVNODEREF, and its distance from the camera */
	NavNodeRef FindHoveredPoly(const ARecastNavMesh* NavMesh, const FSceneView& View, const FVector2D& CursorPos, double& OutDistance) const;

	/** Highlights the hovered nav link and the polys at its ends, and draws its info panel */
	void DrawLinkHoverInfo(UCanvas* Canvas, UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const FVector2D& CursorPos) const;

	/** Fills OutInfo for the hovered nav link: its info panel lines and the polys at its ends */
	void GatherLinkHoverInfo(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FHoverInfo& OutInfo) const;

	/** Finds where the nav link comes from: a jump config, a registered custom link, or an actor whose links match its ends */
	void FindLinkSource(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& OutSource) const;

	/** Finds the navmesh jump config that generated the link, from its id */
	static void FindJumpConfigLinkSource(const ARecastNavMesh* NavMesh, const FNavLinkId LinkId, FLinkSourceInfo& OutSource);

	/** Finds the owner of the custom link registered with the navigation system under the link id */
	static void FindCustomLinkSource(UWorld* World, const FNavLinkId LinkId, FLinkSourceInfo& OutSource);

	/** Finds the actor whose links best match the link ends, in the nav octree then among the actors */
	static void FindMatchingLinkSource(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& OutSource);

	/** Finds the nav octree element whose link modifiers best match the link ends, and the components close enough to be candidates */
	static void FindOctreeLinkMatch(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& InOutMatch, TArray<TPair<const UActorComponent*, double>>& OutComponentCandidates);

	/** Matches one nav octree element's links against the link ends, updating the best match and the component candidates */
	static void MatchOctreeElementLinks(const FNavigationOctreeElement& Element, UNavigationSystemV1* NavSys, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, const double GuessTolerance, FLinkSourceInfo& InOutMatch, TArray<TPair<const UActorComponent*, double>>& OutComponentCandidates);

	/** Finds the actor whose own links or custom link components best match the link ends */
	static void FindActorLinkMatch(UWorld* World, const ARecastNavMesh* NavMesh, const FNavMeshSceneProxyData::FHoverLink& Link, FLinkSourceInfo& InOutMatch);

	/** Highlights the hovered poly and draws its info panel */
	void DrawPolyHoverInfo(UCanvas* Canvas, const ARecastNavMesh* NavMesh, const NavNodeRef PolyRef, const FVector2D& CursorPos) const;

	/** Fills OutInfo for the hovered poly, returns false if PolyRef is invalid */
	bool GatherPolyHoverInfo(const ARecastNavMesh* NavMesh, const NavNodeRef PolyRef, FHoverInfo& OutInfo) const;

	/** Draws the info panel lines next to the cursor, kept inside the canvas */
	static void DrawInfoPanel(UCanvas* Canvas, const FVector2D& CursorPos, const TArray<FHoverLine>& Lines);

	TArray<FNavMeshSceneProxyData::FHoverLink> HoverLinks;
	TWeakObjectPtr<const ARecastNavMesh> HoverNavMesh;
	FVector HoverDrawOffset = FVector::ZeroVector;
	mutable TOptional<FLinkHoverCache> CachedLinkHover;
	bool bDrawHoveredPolyInfo = false;
	bool bDrawHoveredLinkInfo = false;
};

#endif // WITH_RECAST && UE_ENABLE_DEBUG_DRAWING
