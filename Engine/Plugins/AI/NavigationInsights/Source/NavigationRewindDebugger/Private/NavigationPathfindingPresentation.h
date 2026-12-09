// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "NavigationPathfindingTarget.h"

namespace UE::Navigation::Rewind
{
	/** Formatting shared by recorded pathfind cards, lists, tracks, and viewport labels. */
	FText GetPathfindingLengthText(double Centimeters);
	FText GetPathfindingDurationText(double Seconds);
	FText GetPathfindingCostText(double Cost);
	/**
	 * Path card text for a corridor whose polygons are not all recorded, such as "14 of 41 corridor polygons recorded";
	 * names the polygons whose tiles were dropped after the wait limit. Empty when every corridor polygon is recorded.
	 */
	FText GetPathTileCoverageText(int32 CorridorPolygons, int32 CoveredPolygons, int32 DroppedPolygons, double MaxWaitSeconds);
	FText GetPathfindingPositionText(const FVector& Position);
	FString GetReadablePathfindingOwnerName(const FString& Name);
	FText GetPathfindingItemTitle(const FNavigationPathfindingTarget& Target, int32 PointCount);
	constexpr double PathfindingMarkerTolerance = 1.;
	constexpr float PathfindingActionHeight = 24.f;
	constexpr float PathfindingActionWidth = 64.f;
}

