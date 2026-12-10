// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathTypes.h"

#define UE_API NAVDRIVABLEPATH_API

namespace UE::NavDrivablePath
{
	struct FArcHalfPlaneForm;
	struct FArcPath;
	struct FPolygonFreeSpace;

	/**
	 * Free space as the band a sideways cast from the route reaches, bounded by walls built from a polygon free space's walls (Build).
	 * A path is inside when no primitive crosses a wall, so it must start inside. The polygons must outlive the band; they answer the
	 * slope. Probe marks scratch stamps, so one thread probes a band at a time.
	 */
	struct FBandFreeSpace
	{
		/**
		 * Takes the containment tolerance and the bucket size from the polygons. A path the band accepts may still leave the polygons:
		 * through a wall AppendWalls cut short at a tile border, or by the float rounding of the wall test.
		 */
		UE_API explicit FBandFreeSpace(const FPolygonFreeSpace& InPolygons);

		/**
		 * Replaces the walls with the boundary of the space a sideways cast of RangeFromRoute reaches from Route; space behind an obstacle
		 * or in a side room is left out. False, and empty, when the polygons hold no walls, Route has fewer than two distinct points,
		 * RangeFromRoute is not positive, or fewer than three walls remain after the shift outward.
		 */
		UE_API bool Build(TConstArrayView<FVector2D> Route, double RangeFromRoute);

		/** Drops the walls and the grid; keeps the polygons and the tolerance. */
		UE_API void Reset();

		int32 NumWalls() const
		{
			return Walls.Num();
		}

		/** Returns the walls, shifted outward by the tolerance and joined at the corners, in no order a caller may rely on. */
		TConstArrayView<FWall> GetWalls() const
		{
			return Walls;
		}

		/**
		 * True when no primitive crosses a wall; Path.Start must lie inside. The walls are tested in float, so a wall within about 1e-7 of
		 * the band's extent of a primitive may be judged either way.
		 */
		UE_API bool IsArcPathInside(const FArcPath& Path) const;

		/**
		 * Free distance from Point, which must lie inside, along the unit Direction, at most MaxDistance. The wall normal
		 * is set only when one wall ended the ray: not when the range ended in free space or the ray left through a vertex.
		 */
		UE_API FProbeResult Probe(const FVector2D& Point, const FVector2D& Direction, double MaxDistance) const;

		/** Returns FPolygonFreeSpace::GetSlopeCorrectedRadius of the polygons: the band holds no slopes. */
		UE_API double GetSlopeCorrectedRadius(const FArcPath& Path, double MinTurnRadius) const;

	private:
		using FWallIndices = TArray<int32, TInlineAllocator<32>>;

		/** Walls per block, the unit BlockBucketOffsets counts in. */
		static constexpr int32 WallsPerBlock = 8;

		/** Eight walls as parallel float arrays in the band's frame, from Origin: the start, the end minus the start and its squared length. */
		struct alignas(32) FWallBlock
		{
			float StartX[WallsPerBlock];
			float StartY[WallsPerBlock];
			float DeltaX[WallsPerBlock];
			float DeltaY[WallsPerBlock];
			float LengthSquared[WallsPerBlock];
		};

		/** Appends the wall Start-End, already shifted out of the band; one shorter than rounding is dropped. */
		void AddWall(const FVector2D& Start, const FVector2D& End);

		/**
		 * Files every wall into the buckets its box overlaps, as float blocks, once Build has them all; a grid past the bucket cap
		 * coarsens the buckets.
		 */
		void BuildBucketIndex();

		/** Calls Visit with the index of every bucket whose cell meets Bounds, which must lie within the grid. */
		template <typename VisitorType>
		void ForEachBucketOf(const FBox2D& Bounds, const VisitorType& Visit) const;

		/** Writes wall WallIndex into lane Lane of bucket Bucket's blocks, in the band's float frame. */
		void SetLane(int32 Bucket, int32 Lane, int32 WallIndex);

		/** The grid's buckets whose cells meet Box, Max exclusive, clamped to the grid; empty for a box past the grid or an unbuilt band. */
		FIntRect GetBucketsOverlapping(const FBox2D& Box) const;

		/** Collects the indices of the walls whose boxes overlap Box, each once, in bucket order. */
		void GatherWallsOverlapping(const FBox2D& Box, FWallIndices& OutIndices) const;

		/** Returns the bucket holding Point in the absolute coordinates FirstBucket is in; filing and lookup both map through here. */
		FIntPoint GetBucketCoordinate(const FVector2D& Point) const;

		/** True when HitsBlock holds for a block of one of the buckets. */
		template <typename HitsBlockType>
		bool IsAnyWallBlockHit(const FIntRect& Buckets, const HitsBlockType& HitsBlock) const;

		/** True when the arc meets a wall of the block; its ends count. */
		static bool DoesArcCrossAnyWall(const FArcHalfPlaneForm& Arc, const FWallBlock& Block);

		/**
		 * True when the straight from Start by Delta, in the band's frame, meets a wall of the block; touching counts, running along a
		 * wall does not.
		 */
		static bool DoesStraightCrossAnyWall(const FVector2f& Start, const FVector2f& Delta, const FWallBlock& Block);

		/** The free space whose walls the band is cast against and which answers the slope; it must outlive the band. */
		const FPolygonFreeSpace& Polygons;
		TArray<FWall> Walls;
		/** Parallel to Walls. */
		TArray<FBox2D> WallBounds;
		/** The bucket grid over the walls' box: its corner in bucket coordinates and its size. */
		FIntPoint FirstBucket = FIntPoint::ZeroValue;
		int32 NumBucketColumns = 0;
		int32 NumBucketRows = 0;
		/** The point the blocks' float coordinates, and a primitive under test, are measured from: the center of the walls' box. */
		FVector2D Origin = FVector2D::ZeroVector;
		/** The walls of each bucket as blocks, contiguous per bucket; BlockBucketOffsets has one entry per bucket plus one, in blocks. */
		TArray<FWallBlock> WallBlocks;
		TArray<int32> BlockBucketOffsets;
		/** WallsPerBlock entries per block: the wall each lane holds; the pad lanes of a bucket's last block repeat its last wall. */
		TArray<int32> BlockWallIndices;
		/** Holds one over the polygons' bucket size, halved while the walls' grid would pass the bucket cap. */
		double InverseBucketSize = 1.;
		double Tolerance = 0.;
		/** One stamp per wall; a probe marks what it gathered instead of sorting, so pad lanes and shared buckets repeat nothing. */
		mutable TArray<uint32> Stamps;
		mutable uint32 StampValue = 0;
	};
}

#undef UE_API
