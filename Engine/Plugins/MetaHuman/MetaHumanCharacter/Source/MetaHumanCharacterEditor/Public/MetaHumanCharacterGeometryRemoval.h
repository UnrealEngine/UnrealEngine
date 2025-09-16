// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"

struct FImage;
class FText;
class USkeletalMesh;
class UTexture2D;

namespace UE::MetaHuman::GeometryRemoval
{
	/**
	 * Any triangles *fully* covered by pixel values below this threshold in a hidden face map will 
	 * be removed.
	 * 
	 * In other words, geometry will be removed in regions of the hidden face map that are closer to 
	 * zero (i.e. black) than this.
	 */
	constexpr float DefaultMaxCullValue = 0.1f;
	
	/**
	 * Geometry in regions of the hidden face map that are closer to one (i.e. white) than this 
	 * will be left untouched.
	 */
	constexpr float DefaultMinKeepValue = 0.8f;

	/**
	 * Vertices in regions of the hidden face map that are between MaxCullValue and MinKeepValue
	 * will be "shrunk", i.e. moved in the opposite direction of their vertex normal. 
	 * 
	 * This helps to keep them out of the way without removing them completely.
	 * 
	 * The distance a vertex will be moved depends on its pixel value in the hidden face map.
	 * The distance is calculated by using the pixel value as a weight to interpolate between 0 
	 * and the specified maximum distance.
	 * 
	 * In other words, pixels close to MaxCullValue will be shrunk the maximum distance, whereas
	 * pixels close to MinKeepValue will be moved very little.
	 */
	constexpr float DefaultMaxShrinkDistance = 2.5f;
	
	/**
	 * Combines the source hidden face maps onto a provided destination map, so that multiple sets 
	 * of hidden faces can be removed in one call.
	 * 
	 * OutDestinationMap will be initialized by this function.
	 * 
	 * Returns false if the inputs are invalid in some way (e.g. zero size source texture) and sets
	 * OutFailureReason to an explanation for the failure.
	 */
	bool METAHUMANCHARACTEREDITOR_API TryCombineHiddenFaceMapsToImage(TConstArrayView<TNotNull<UTexture2D*>> SourceMaps, FImage& OutDestinationMap, FText& OutFailureReason);

	/**
	 * Combines the source hidden face maps onto a provided destination map, so that multiple sets 
	 * of hidden faces can be removed in one call.
	 * 
	 * DestinationMap only needs to be a valid UTexture2D object. It doesn't need to be initialized 
	 * in any particular way.
	 * 
	 * Returns false if the inputs are invalid in some way (e.g. zero size source texture) and sets
	 * OutFailureReason to an explanation for the failure.
	 */
	bool METAHUMANCHARACTEREDITOR_API TryCombineHiddenFaceMapsToTexture(TConstArrayView<TNotNull<UTexture2D*>> SourceMaps, TNotNull<UTexture2D*> DestinationMap, FText& OutFailureReason);

	/**
	 * Removes and shrinks geometry in a skeletal mesh LOD according to the given HiddenFaceMap.
	 * 
	 * This is used to remove geometry that will be hidden, e.g. geometry of a body that is hidden
	 * by the clothing being worn on the body. This is done to avoid wasting performance and memory
	 * on geometry that will never be seen, but also to stop unseen geometry from intersecting with
	 * the geometry in front of it, e.g. the body showing through the clothes due to Z-fighting or 
	 * coarser geometry being used at lower LODs.
	 * 
	 * At the edges of the hidden area, e.g. around the edges of the clothes, there will be 
	 * geometry that is partially visible and therefore can't be removed, but could still intersect
	 * with geometry in front of it. For this reason, this function provides the ability to 
	 * "shrink" geometry by moving it a small distance in the opposite direction of its normal.
	 * 
	 * HiddenFaceMap is an image that controls which geometry will be removed or shrunk. For each
	 * vertex that's processed, the vertex's UV will be used to look up the HiddenFaceMap to 
	 * determine what modification to make to the vertex, if any.
	 * 
	 * MaterialSlotsToProcess is an optional list of names of material slots (which correspond to 
	 * mesh sections) to operate on. If the list is empty, all material slots will be processed.
	 * 
	 * To understand how the hidden face map pixel values are used, see the comments on the default
	 * values for MaxCullValue, MinKeepValue and MaxShrinkDistance above.
	 */
	bool METAHUMANCHARACTEREDITOR_API RemoveAndShrinkGeometry(
		TNotNull<USkeletalMesh*> SkeletalMesh, 
		int32 LODIndex,
		const FImage& HiddenFaceMap,
		TConstArrayView<FName> MaterialSlotsToProcess = TConstArrayView<FName>(),
		float MaxCullValue = DefaultMaxCullValue,
		float MinKeepValue = DefaultMinKeepValue,
		float MaxShrinkDistance = DefaultMaxShrinkDistance);

}
