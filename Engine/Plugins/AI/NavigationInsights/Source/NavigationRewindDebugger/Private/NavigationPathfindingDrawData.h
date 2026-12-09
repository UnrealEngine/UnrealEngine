// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/IntRect.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationStateModel.h"

enum class ENavigationPathfindingMarkerShape : uint8
{
	Circle, Diamond, Cross
};

struct FNavigationPathfindingDrawPoint
{
	FVector Position = FVector::ZeroVector;
	FNavigationPathfindingTarget Target;
	/** Marker half-size in viewport pixels. */
	double Size = 5.;
	FColor Color = FColor::White;
	bool bPartialEnd = false;
	float StrokeWidth = 3.f;
	ENavigationPathfindingMarkerShape Shape = ENavigationPathfindingMarkerShape::Cross;
	/** Coincident logical roles remain inspectable while sharing one marker. */
	TArray<FNavigationPathfindingTarget> Roles;
	FText Label;
	bool bMerged = false;
};

struct FNavigationPathfindingDrawLine
{
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	FNavigationPathfindingTarget Target;
	FColor Color = FColor(134, 185, 239);
	float Thickness = 3.f;
	float GapSize = 6.f;
};

struct FNavigationPathfindingDrawTriangle
{
	FVector A = FVector::ZeroVector;
	FVector B = FVector::ZeroVector;
	FVector C = FVector::ZeroVector;
	FNavigationPathfindingTarget Target;
};

struct FNavigationPathfindingHit
{
	FNavigationPathfindingTarget Target;
	double Distance = DBL_MAX;
	double Pixels = DBL_MAX;
	bool bHit = false;
	FNavigationPathfindingTarget CompetingTarget;
	int32 Candidates = 0;
};

/** Projection used by canvas markers and geometry picking in the active viewport. */
struct FNavigationPathfindingPickView
{
	FMatrix ViewProjection = FMatrix::Identity;
	FIntRect ViewRect;
	FVector2D Pointer = FVector2D::ZeroVector;
};

/** Immutable world-space geometry; every pick uses the exact positions sent to the renderer. */
struct FNavigationPathfindingDrawData
{
	FNavigationPathfindingQueryKey Query;
	double GeometryTime = 0.;
	FVector Offset = FVector::ZeroVector;
	TArray<FNavigationPathfindingDrawPoint> Points;
	TArray<FNavigationPathfindingDrawLine> Lines;
	TArray<FNavigationPathfindingDrawLine> DashedLines;
	TArray<FNavigationPathfindingDrawTriangle> Triangles;
	TArray<FNavigationPathfindingSegment> Segments;
	TArray<FNavigationRecordedLink> Links;
	int32 CorridorPolygons = 0;
	int32 MissingPolygons = 0;
	int32 ExtentBoxes = 0;
	int32 PathPointCount = 0;
	FBox Bounds = FBox(ForceInit);

	/** Matches a link's identity and recorded endpoint pair to an actual path traversal. */
	static bool IsLinkTraversal(const FNavigationRecordedLink& Link, uint64 LinkId, const FVector& Start, const FVector& End, bool* OutForward = nullptr);
	static bool IsLinkOnPath(const UE::Navigation::FPathfindingRecord& Query, const FNavigationRecordedLink& Link);
	static TSharedRef<FNavigationPathfindingDrawData> Build(FNavigationEventReadModel& Model,
		FNavigationPathfindingQueryKey Key, double DrawZOffset);
	/** Endpoints and selected intermediate points remain visible for drawing and picking. */
	bool IsMarkerVisible(const FNavigationPathfindingDrawPoint& Point,
		const FNavigationPathfindingTarget* Selected = nullptr) const;
	/** Cache rebuilds preserve a pending click when rendered pick geometry remains identical. */
	bool HasSamePickGeometry(const FNavigationPathfindingDrawData& Other) const;
	/** Pixel scale is Constant + PerDistance * depth, for orthographic and perspective views. */
	FNavigationPathfindingHit Pick(const FVector& Origin, const FVector& Direction,
		double Constant, double PerDistance, double SurfaceDepth = DBL_MAX,
		const FNavigationPathfindingPickView* View = nullptr,
		const FNavigationPathfindingTarget* Selected = nullptr) const;
};
