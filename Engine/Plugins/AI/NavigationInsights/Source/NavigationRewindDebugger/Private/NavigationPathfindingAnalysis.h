// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

enum class ENavigationPathfindingIssueRule : uint8
{
	EndpointNotNavigable,
	NoNavigationData,
	OutOfNodes,
	RepeatedFailure,
};

enum class ENavigationPathfindingIssueSeverity : uint8
{
	Information,
	Warning,
	Error
};

/** Analysis-only defaults; distances are centimeters and times are seconds. */
struct FNavigationPathfindingThresholds
{
	static constexpr double RepeatedFailureWindow = 2.;
	static constexpr double EndpointTolerance = 25.;
	static constexpr int32 RepeatedFailureCount = 3;
};

struct FNavigationPathfindingIssue
{
	ENavigationPathfindingIssueRule Rule = ENavigationPathfindingIssueRule::EndpointNotNavigable;
	ENavigationPathfindingIssueSeverity Severity = ENavigationPathfindingIssueSeverity::Warning;
	uint64 OwnerId = 0;
	TArray<uint64> QueryIds;
	FString Reason;
	FString Advice;
	double DetectionTime = 0.;
	bool bStartEndpoint = false;
	bool bEndEndpoint = false;
};

/**
 * Chronological issue analysis for one world and navmesh filter that survives between updates. While pathfinds are only
 * appended after the last analyzed one, an update analyzes just the new pathfinds; any other change starts over.
 */
class FNavigationPathfindingIssueAnalysis
{
public:
	FNavigationPathfindingIssueAnalysis();
	~FNavigationPathfindingIssueAnalysis();
	FNavigationPathfindingIssueAnalysis(const FNavigationPathfindingIssueAnalysis&) = delete;
	FNavigationPathfindingIssueAnalysis& operator=(const FNavigationPathfindingIssueAnalysis&) = delete;

	/** Issues in detection order, as of the last update. */
	const TArray<FNavigationPathfindingIssue>& GetIssues() const;
	/** Number of pathfinds analyzed so far. */
	int32 GetAnalyzedQueryCount() const;
	/** How many updates analyzed everything from the start, and how many only appended. */
	uint64 GetFullUpdates() const;
	uint64 GetAppendUpdates() const;

private:
	friend class FNavigationEventReadModel;
	struct FState;
	TUniquePtr<FState> State;
};

enum class ENavigationPathfindingDirtyRelationship : uint8
{
	OverlappedDirtyRequest, InvalidatedByTileUpdate
};

/** Dirty candidates are copied by provider index; an association does not identify a unique cause. */
struct FNavigationPathfindingDirtyRelationship
{
	uint64 QueryId = 0;
	uint64 DirtyEventIndex = 0;
	ENavigationPathfindingDirtyRelationship Kind = ENavigationPathfindingDirtyRelationship::OverlappedDirtyRequest;
	TOptional<double> InvalidationTime;
	double DirtyTime = 0.;
	uint64 NavDataId = 0;
	FString Source;
	FBox Bounds = FBox(ForceInit);
	TArray<FIntPoint> MarkedTiles;
	/** Missing coordinates cannot exclude a tile when the recorded list was capped. */
	bool bMarkedTilesCapped = false;

	/** A capped list cannot exclude coordinates omitted from the recording. */
	bool CanIncludeTile(const FIntPoint& Tile) const
	{
		return bMarkedTilesCapped || MarkedTiles.Contains(Tile);
	}
};

/** Failed and partial are independent counts, matching the recorded result and partial flag. */
struct FNavigationPathfindingCounts
{
	uint64 Queries = 0;
	uint64 Failed = 0;
	uint64 Partial = 0;
};

struct FNavigationPathfindingSegment
{
	int32 Index = INDEX_NONE;
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	double Length = 0.;
	/** Search-cost increments attributed to this corridor leg, not a new geometric cost calculation. */
	TOptional<double> LegCost;
	TArray<uint64> CrossedPolygons;
	uint64 LinkId = 0;
	bool bIsNavLink = false;
};

enum class ENavigationPathfindingItemKind : uint8
{
	Polygon,
	Link
};

/** Missing historical geometry or custom filter predicates remain explicitly unknown. */
struct FNavigationPathfindingItemExplanation
{
	bool bQueryFound = false;
	bool bInCorridor = false;
	bool bCorridorMembershipKnown = false;
	int32 CorridorIndex = INDEX_NONE;
	TOptional<uint8> Area;
	TOptional<float> AreaCost;
	TOptional<float> EnteringCost;
	TOptional<bool> ExcludedByFilter;
	TOptional<bool> EnteredThroughLink;
	FString Reason;
};

