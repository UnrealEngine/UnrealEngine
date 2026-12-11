// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoxTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "VectorTypes.h"

namespace UE::Geometry
{
struct FBoxPackResult
{
	/** Width and height of the domain the boxes are placed in */
	FVector2d DomainSize = FVector2d::Zero();

	/** Factor the boxes are scaled by to fit the max width. 1 if they fit unscaled. */
	double BoxScale = 1.0;

	/** Factor the gap is scaled by. Below 1 only if no box scale above 0 was found that fits the max width with the full gap. */
	double GapScale = 1.0;
};

/**
 * Places boxes without overlap in a domain with the given aspect ratio, except that boxes can go in other boxes' empty rectangles. Doesn't rotate the boxes.
 * Boxes are placed in order of decreasing height, each in the smallest free space left beside or above earlier boxes, or on a new shelf.
 * Non-finite and negative size components are treated as 0.
 * @param Gap Smallest distance between boxes. Boxes keep Gap / 2 from the domain's border. A negative or non-finite value is treated as 0.
 * @param OutMinCorners Placed min corner of each box, after any scaling
 * @param AspectRatio Width over height of the domain. A non-positive or non-finite value is treated as 1.
 * @param MaxWidth If positive and the domain would be wider, scale the boxes down to fit a domain of this width, keeping the gap. The scale is within 0.1% of the largest found to fit.
 *   If the gaps alone don't fit, the unconstrained packing is scaled down to this width instead, gap included.
 * @param EmptyRects Rectangles inside each box that its content doesn't cover. Relative to the box's min corner, unscaled. Boxes placed in them keep Gap from the box's content.
 *   Either empty or one array per box. A box's rectangles must not overlap each other.
 */
GEOMETRYCORE_API FBoxPackResult PackBoxes(TConstArrayView<FVector2d> Sizes, double Gap, TArray<FVector2d>& OutMinCorners, double AspectRatio = 1.0, double MaxWidth = 0.0,
	TConstArrayView<TArray<FAxisAlignedBox2d>> EmptyRects = {});

/** Changes when PackBoxes can give a different result for the same input. Hash it to invalidate cached results. */
GEOMETRYCORE_API extern const FGuid BoxPackingAlgorithmVersion;
} // namespace UE::Geometry
