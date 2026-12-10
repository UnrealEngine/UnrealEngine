// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavLinkCustomComponentVisualizer.h"

#include "AI/Navigation/NavigationTypes.h"
#include "GameFramework/Actor.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "NavAreas/NavArea.h"
#include "NavAreas/NavArea_Null.h"
#include "NavLinkCustomComponent.h"
#include "NavLinkRenderingProxy.h"
#include "PrimitiveDrawingUtils.h"
#include "PrimitiveSceneProxy.h"
#include "SceneView.h"
#include "Templates/Casts.h"

namespace UE::NavLinkCustomComponentVisualizer::Private
{
	/** Wireframe version of the point link drawing done by FNavLinkRenderingProxy::DrawLinks (no material needed) */
	void DrawLink(FPrimitiveDrawInterface* PDI, const FNavLinkRenderingProxy::FNavLinkDrawing& Link)
	{
		static constexpr float LinkArcHeight = 0.4f;
		static constexpr float LinkThickness = 3.5f;
		static constexpr float ArrowSize = 30.f;
		static constexpr int32 SnapSides = 10;

		const uint32 Segments = static_cast<uint32>(FMath::Max(LinkArcHeight * (Link.Right - Link.Left).Size() / 10., 8.));
		FPrimitiveSceneProxy::DrawArc(PDI, Link.Left, Link.Right, LinkArcHeight, Segments, Link.Color, SDPG_World, LinkThickness);

		const FVector VOffset(0, 0, FVector::Dist(Link.Left, Link.Right) * 1.333f);
		if (Link.Direction != ENavLinkDirection::RightToLeft)
		{
			FPrimitiveSceneProxy::DrawArrowHead(PDI, Link.Right, Link.Left + VOffset, ArrowSize, Link.Color, SDPG_World, LinkThickness);
		}
		if (Link.Direction != ENavLinkDirection::LeftToRight)
		{
			FPrimitiveSceneProxy::DrawArrowHead(PDI, Link.Left, Link.Right + VOffset, ArrowSize, Link.Color, SDPG_World, LinkThickness);
		}

		// snap cylinders on both ends
		const float SnapHalfHeight = Link.SnapHeight < 0.f ? FNavigationSystem::FallbackAgentHeight / 2 : Link.SnapHeight;
		DrawWireCylinder(PDI, Link.Left, FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector, Link.Color, Link.SnapRadius, SnapHalfHeight, SnapSides, SDPG_World);
		DrawWireCylinder(PDI, Link.Right, FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector, Link.Color, Link.SnapRadius, SnapHalfHeight, SnapSides, SDPG_World);
	}

	/** Wireframe version of the segment link drawing: both segments, a few thin arcs across the link and, at each end of the segments, the same arc, arrows and snap cylinders as a point link */
	void DrawSegmentLink(FPrimitiveDrawInterface* PDI, const FNavLinkRenderingProxy::FNavLinkSegmentDrawing& Link)
	{
		static constexpr float LinkArcHeight = 0.4f;
		static constexpr float LinkThickness = 3.5f;
		static constexpr float InnerArcThickness = 1.5f;
		static constexpr int32 NumInnerArcs = 3;

		PDI->DrawLine(Link.LeftStart, Link.LeftEnd, Link.Color, SDPG_World, LinkThickness);
		PDI->DrawLine(Link.RightStart, Link.RightEnd, Link.Color, SDPG_World, LinkThickness);

		// thin arcs evenly spaced between the arcs at each end of the segments
		for (int32 ArcIndex = 1; ArcIndex <= NumInnerArcs; ++ArcIndex)
		{
			const float Alpha = static_cast<float>(ArcIndex) / (NumInnerArcs + 1);
			const FVector Left = FMath::Lerp(Link.LeftStart, Link.LeftEnd, Alpha);
			const FVector Right = FMath::Lerp(Link.RightStart, Link.RightEnd, Alpha);
			const uint32 Segments = static_cast<uint32>(FMath::Max(LinkArcHeight * (Right - Left).Size() / 10., 8.));
			FPrimitiveSceneProxy::DrawArc(PDI, Left, Right, LinkArcHeight, Segments, Link.Color, SDPG_World, InnerArcThickness);
		}

		FNavLinkRenderingProxy::FNavLinkDrawing EdgeLink;
		EdgeLink.Direction = Link.Direction;
		EdgeLink.Color = Link.Color;
		EdgeLink.SnapRadius = Link.SnapRadius;
		EdgeLink.SnapHeight = Link.SnapHeight;
		EdgeLink.SupportedAgentsBits = Link.SupportedAgentsBits;

		EdgeLink.Left = Link.LeftStart;
		EdgeLink.Right = Link.RightStart;
		DrawLink(PDI, EdgeLink);

		EdgeLink.Left = Link.LeftEnd;
		EdgeLink.Right = Link.RightEnd;
		DrawLink(PDI, EdgeLink);
	}
} // UE::NavLinkCustomComponentVisualizer::Private

void FNavLinkCustomComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	const UNavLinkCustomComponent* LinkComponent = Cast<const UNavLinkCustomComponent>(Component);
	const AActor* Owner = LinkComponent ? LinkComponent->GetOwner() : nullptr;
	if (!Owner)
	{
		return;
	}

	// Link points and obstacle box are relative to the owner, as in UNavLinkCustomComponent::GetNavigationData
	const FTransform LocalToWorld = Owner->GetTransform();

	const FNavigationLinkVariant LinkMod = LinkComponent->GetLinkVariantModifier();
	if (const FNavigationSegmentLink* SegmentLinkMod = LinkMod.TryGet<FNavigationSegmentLink>())
	{
		UE::NavLinkCustomComponentVisualizer::Private::DrawSegmentLink(PDI, FNavLinkRenderingProxy::FNavLinkSegmentDrawing(LocalToWorld, *SegmentLinkMod));
	}
	else
	{
		UE::NavLinkCustomComponentVisualizer::Private::DrawLink(PDI, FNavLinkRenderingProxy::FNavLinkDrawing(LocalToWorld, LinkMod.Get<FNavigationLink>()));
	}

	if (LinkComponent->HasBoxObstacle())
	{
		const FColor ObstacleColor = UNavArea::GetColor(LinkComponent->GetObstacleAreaClass());
		const FBox ObstacleBox = FBox::BuildAABB(LinkComponent->GetObstacleOffset(), LinkComponent->GetObstacleExtent());
		DrawWireBox(PDI, LocalToWorld.ToMatrixWithScale(), ObstacleBox, ObstacleColor, SDPG_World, 2.f);
	}
}
