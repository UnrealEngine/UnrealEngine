// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VectorTypes.h"
#include "FrameTypes.h"

namespace UE::Geometry
{
	/**
	 * One cyclic symmetry of a shape -- a mirror, or an n-fold rotation.
	 */
	class IMeshSymmetrySource
	{
	public:
		virtual ~IMeshSymmetrySource() = default;

		/** Map a point through the symmetry transform (i.e. apply a reflection, or a rotation by 2*pi/n). */
		virtual FVector3d MapPoint(const FVector3d& Point) const = 0;

		/** Number of times MapPoint must be applied to return points to where they started: 2 for a mirror or 180-degree rotation, n for a 2*pi/n rotation. */
		virtual int32 GetOrder() const = 0;

		/** Project a point onto the symmetry's fixed set (i.e. on to the mirror plane or rotation axis). */
		virtual FVector3d ProjectToFixedSet(const FVector3d& Point) const = 0;

		/** Which region the point lies in: 0 on the fixed set, a distinct stable nonzero label per region (i.e. indicating a side of the mirror, or section of rotation symmetry). */
		virtual int8 RegionOfPoint(const FVector3d& Point) const = 0;
	};

	class FExtrinsicPlaneSymmetry : public IMeshSymmetrySource
	{
	public:
		explicit FExtrinsicPlaneSymmetry(const FFrame3d& Plane)
			: PlaneNormal(Plane.Z())
			, PlaneOrigin(Plane.Origin)
		{
		}

		virtual FVector3d MapPoint(const FVector3d& Point) const override
		{
			return Point - 2.0 * (Point - PlaneOrigin).Dot(PlaneNormal) * PlaneNormal;
		}

		virtual int32 GetOrder() const override
		{
			return 2;
		}

		virtual FVector3d ProjectToFixedSet(const FVector3d& Point) const override
		{
			return Point - (Point - PlaneOrigin).Dot(PlaneNormal) * PlaneNormal;
		}

		virtual int8 RegionOfPoint(const FVector3d& Point) const override
		{
			const double SignedDist = (Point - PlaneOrigin).Dot(PlaneNormal);
			return (SignedDist > 0.0) ? (int8)1 : (SignedDist < 0.0 ? (int8)-1 : (int8)0);
		}

	private:
		FVector3d PlaneNormal;
		FVector3d PlaneOrigin;
	};
}
