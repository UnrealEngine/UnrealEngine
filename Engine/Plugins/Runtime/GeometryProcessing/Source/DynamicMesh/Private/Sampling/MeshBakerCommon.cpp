// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sampling/MeshBakerCommon.h"
#include "Sampling/MeshBaseBaker.h"
#include "MeshQueries.h"

using namespace UE::Geometry;


/**
 * Find point on Detail mesh that corresponds to point on Base mesh.
 *
 * Cast a single ray from the top of the projection cage (BasePoint + Thickness*Normal)
 * inwards along -Normal for a length of 2*Thickness. Choose nearest triangle along that ray.
 * 
 * If the raycast fails, we fall back to nearest-point. If bFailToNearestPoint is true,
 * the nearest-point test is unbounded, otherwise it has a bounded search distance of Thickness.
 *
 * If all the above fail, return nullptr
 */
const void* UE::Geometry::GetDetailMeshTrianglePoint_Raycast(
	const IMeshBakerDetailSampler* DetailSampler,
	const FVector3d& BasePoint,
	const FVector3d& BaseNormal,
	int32& DetailTriangleOut,
	FVector3d& DetailTriBaryCoords,
	double Thickness,
	bool bFailToNearestPoint
)
{
	// TODO: should we check normals here? inverse normal should probably not be considered valid

	// Cast a single ray from the top of the projection cage (BasePoint + Thickness*Normal)
	// straight down along -Normal for a length of 2*Thickness. FindNearestHitTriangle is
	// backface agnostic, so we only need to traverse this ray once.
	const FRay3d ProjectionRay(BasePoint + Thickness * BaseNormal, -BaseNormal);

	IMeshSpatial::FQueryOptions Options;
	Options.MaxDistance = 2.0 * Thickness;

	int32 HitTID = IndexConstants::InvalidID;
	FVector3d HitBaryCoords;
	double HitDist = TNumericLimits<float>::Max();

	const void* HitMesh = DetailSampler->FindNearestHitTriangle(ProjectionRay, HitDist, HitTID, HitBaryCoords, Options);

	// if we got a valid ray hit, use it
	if (HitMesh && DetailSampler->IsTriangle(HitMesh, HitTID))
	{
		DetailTriangleOut = HitTID;
		DetailTriBaryCoords = HitBaryCoords;
		return HitMesh;
	}

	// if we did not find any hits, try nearest-point
	IMeshSpatial::FQueryOptions OnSurfQueryOptions;
	OnSurfQueryOptions.MaxDistance = Thickness;
	double NearDistSqr = 0;
	int32 NearestTriID = IndexConstants::InvalidID;

	// if we are using absolute nearest point as a fallback, then ignore max distance
	HitMesh = bFailToNearestPoint ?
		DetailSampler->FindNearestTriangle(BasePoint, NearDistSqr, NearestTriID, HitBaryCoords) :
		DetailSampler->FindNearestTriangle(BasePoint, NearDistSqr, NearestTriID, HitBaryCoords, OnSurfQueryOptions);
	if (HitMesh && DetailSampler->IsTriangle(HitMesh, NearestTriID))
	{
		DetailTriangleOut = NearestTriID;
		DetailTriBaryCoords = HitBaryCoords;
		return HitMesh;
	}

	// Returning the hit mesh without a valid triangle would leave DetailTriangleOut unset,
	// so callers would have to re-test the triangle to reject the sample.
	return nullptr;
}


/**
 * Find point on Detail mesh that corresponds to point on Base mesh using minimum distance
 */
const void* UE::Geometry::GetDetailMeshTrianglePoint_Nearest(
	const IMeshBakerDetailSampler* DetailSampler,
	const FVector3d& BasePoint,
	int32& DetailTriangleOut,
	FVector3d& DetailTriBaryCoords)
{
	double NearDistSqr = TNumericLimits<float>::Max();
	int32 NearestTriID = IndexConstants::InvalidID;
	FVector3d NearestBaryCoords = FVector3d::Zero();
	const void* NearestMesh = DetailSampler->FindNearestTriangle(BasePoint, NearDistSqr, NearestTriID, NearestBaryCoords);
	if (NearestMesh && DetailSampler->IsTriangle(NearestMesh, NearestTriID))
	{
		DetailTriangleOut = NearestTriID;
		DetailTriBaryCoords = NearestBaryCoords;
		return NearestMesh;
	}

	return nullptr;
}


