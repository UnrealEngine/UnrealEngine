// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Math/Vector.h"

#define UE_API DATAFLOWSTROKEFIELD_API

struct FDataflowStrokeCurve;
struct FDataflowStrokeCurves;

/**
* Everything that moves a drawing between the screen it was made on and the surface it belongs to.
*
* Kept apart from the curve types so the data stays readable without GeometryCore, and so the tool and
* the node resolve a point the same way rather than each rolling its own.
*/
namespace UE::Dataflow::StrokeCurves
{
	/** A position on a surface and the normal there. */
	struct FSurfacePoint
	{
		FVector3f Position = FVector3f::ZeroVector;
		FVector3f Normal = FVector3f::UpVector;
	};

	/** The frontmost surface point under a world ray. False where the ray misses. */
	UE_API bool ProjectRay(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector& InOrigin, const FVector& InDirection, FSurfacePoint& OutPoint);

	/**
	* The surface point under a world ray whose normal best agrees with one already known.
	*
	* Reopening a camera puts a stored curve back on screen, and a stroke that wraps a silhouette has
	* more than one surface under it on the way back. The normal the point was authored with picks the
	* right one, so the curve does not reappear on the far side of the shape.
	*/
	UE_API bool ProjectRayMatchingNormal(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector& InOrigin, const FVector& InDirection,
		const FVector3f& InExpectedNormal, FSurfacePoint& OutPoint);

	/**
	* The nearest surface point to a world position.
	*
	* Refused past InSearchRadius centimetres, or where the surface faces away from InNormal by more
	* than InNormalThreshold allows as a dot product. Nearest point alone cannot tell the two sides of
	* a thin shape apart, which is what the normal is there to settle.
	*/
	UE_API bool SnapToSurface(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector3f& InPosition, const FVector3f& InNormal,
		float InSearchRadius, float InNormalThreshold, FSurfacePoint& OutPoint);

	/**
	* Interpolated surface normal at the point nearest a world position.
	* False where the surface has no triangles to answer with.
	*/
	UE_API bool FindNearestNormal(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector3f& InPosition, FVector3f& OutNormal);

	/**
	* Carry every curve onto the given surface.
	*
	* A curve breaks wherever a run of its points can no longer be placed, so a drawing that outlives
	* an edit loses the part with nothing under it rather than stretching a segment across the gap.
	*/
	UE_API void ReprojectCurves(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		float InSearchRadius, float InNormalThreshold, FDataflowStrokeCurves& InOutCurves);

	/** Drop the points a Douglas-Peucker pass finds redundant within InTolerance centimetres. */
	UE_API void SimplifyCurve(float InTolerance, FDataflowStrokeCurve& InOutCurve);
}

#undef UE_API
