// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"
#include "ConvexOverlapRemoval.generated.h"

UENUM()
enum class EConvexOverlapRemoval : int32
{
	// Do not remove overlaps between convex hulls
	None = 0,
	// Remove all overlaps between neighboring convex hulls
	All = 1,
	// Only remove overlaps on convex hulls of clusters, ignoring leaf-leaf overlaps
	OnlyClusters = 2,
	// Only remove overlaps between overlapping clusters, ignoring leaf-leaf and cluster-leaf overlaps
	OnlyClustersVsClusters = 3
};