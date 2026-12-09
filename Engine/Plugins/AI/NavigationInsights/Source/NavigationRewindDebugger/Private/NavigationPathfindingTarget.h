// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"

struct FNavigationRecordedLink;

struct FNavigationPathfindingLinkInstance
{
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	FVector SecondaryStart = FVector::ZeroVector;
	FVector SecondaryEnd = FVector::ZeroVector;
	bool bSegment = false;

	bool operator==(const FNavigationPathfindingLinkInstance& Other) const = default;
};

/** A query action belongs to one analysis session, even when query IDs are reused. */
struct FNavigationPathfindingQueryKey
{
	uint64 SessionGeneration = 0;
	uint64 QueryId = 0;

	bool operator==(const FNavigationPathfindingQueryKey& Other) const = default;
};

enum class ENavigationPathfindingTargetKind : uint8
{
	Query, Point, Segment, Polygon, Link, StartExtent, EndExtent,
	RequestedStart, RequestedEnd, ProjectedStart, ProjectedEnd, DestinationGap
};

struct FNavigationPathfindingTarget
{
	FNavigationPathfindingQueryKey Query;
	ENavigationPathfindingTargetKind Kind = ENavigationPathfindingTargetKind::Query;
	uint64 ItemId = 0;
	int32 Index = INDEX_NONE;
	TOptional<FNavigationPathfindingLinkInstance> LinkInstance;
	/** Route point that starts the selected traversal, independent of recorded link geometry. */
	int32 TraversalPointIndex = INDEX_NONE;

	void SetLinkInstance(const FNavigationRecordedLink& Link);
	bool MatchesLink(const FNavigationRecordedLink& Link) const;

	bool operator==(const FNavigationPathfindingTarget& Other) const = default;
};

