// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshSymmetrySource.h"
#include "Skeletonization/MeshMedialAxisSampling.h"
#include "Templates/UniquePtr.h"

#include "DataflowMedialSkeleton.generated.h"

//~ Simple wrapper class to work with medial skeletons in dataflow
// A set of spheres and associated connectivity corresponding to a sampled medial skeleton of a target mesh
USTRUCT()
struct FDataflowMedialSkeleton
{
	GENERATED_USTRUCT_BODY()

public:
	UE::Geometry::MedialAxis::FMedialSkeleton Skeleton;

	// Symmetry to pass to the medial skeleton algorithms, or null if the skeleton has no usable symmetry data
	TUniquePtr<const UE::Geometry::IMeshSymmetrySource> MakeSymmetrySource() const
	{
		if (!SymmetryPlane.IsSet() || Skeleton.ClusterToSymCluster.Num() != Skeleton.Spheres.Num() || Skeleton.ClusterToSymCluster.IsEmpty())
		{
			return nullptr;
		}
		return MakeUnique<UE::Geometry::FExtrinsicPlaneSymmetry>(*SymmetryPlane);
	}

	// Record the mirror symmetry plane that the skeleton's symmetry data was built against
	void SetSymmetryPlane(const UE::Geometry::FFrame3d& InSymmetryPlane)
	{
		SymmetryPlane = InSymmetryPlane;
	}

	// Forget any symmetry data
	void ClearSymmetry()
	{
		SymmetryPlane.Reset();
	}

private:
	// Transform representing the mirror symmetry plane of the skeleton, if any, with Z-axis aligned to the plane normal.
	TOptional<UE::Geometry::FFrame3d> SymmetryPlane;
};

