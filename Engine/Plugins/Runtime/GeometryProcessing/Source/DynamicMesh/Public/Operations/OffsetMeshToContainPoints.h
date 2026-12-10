// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/NumericLimits.h"
#include "MeshAdapter.h"
#include "Templates/Function.h"
#include "VectorTypes.h"

#define UE_API DYNAMICMESH_API

namespace UE::Geometry
{

class FDynamicMesh3;

/**
 * Given a mesh and a set of points, optionally with normals, attempts to move the mesh vertices so the mesh 'contains' the points.
 * Can be used to adjust a simplified collision mesh to satisfy a desired collision margin vs more detailed sampled shape.
 *
 * For each point, moves the vertices of its nearest triangle(s). Does not change mesh topology. Avoids flipping triangles.
 * Each point can set a margin to keep inside the mesh, and a fraction to move the mesh only part of the way. TriangleContainScaleF can scale that fraction.
 * Can optionally specify fixed vertices and movement limits, which can prevent it from containing the points.
 */
class FOffsetMeshToContainPoints
{
public:
	struct FPoint
	{
		FVector3d Position;

		/**
		 * Optional unit surface normal at the point. If not zero, the point is only measured against triangles with a normal within MaxNormalAngle of it.
		 * If zero, the point is measured against its nearest triangle whichever way the triangle faces.
		 */
		FVector3d Normal = FVector3d::Zero();

		/** Distance inside the mesh to bring the point to. Negative to let the point stay that far outside the mesh. */
		double Margin = 0.;

		/** Fraction to remove of the distance the point starts short of Margin. From 0 to 1. */
		double ContainFraction = 1.;
	};

	/** Limit on the distance a vertex moves from its initial position */
	double MaxOffset = TNumericLimits<double>::Max();

	/**
	 * Limit on how far a vertex moves, as a multiple of the largest distance a point is outside one of the vertex's triangles.
	 * A vertex on a sharp ridge has to move many times that distance to contain the points on both sides of the ridge.
	 * At 2, a ridge between two faces is limited when the angle between the faces is under 60 degrees. Points near a limited vertex can stay outside.
	 * Not a hard limit: a vertex moved to avoid flipping a triangle can exceed it. Use MaxOffset for a hard limit.
	 */
	double MiterLimit = 2.;

	/** A point is only measured against triangles whose normal is within this angle of the point's normal (in degrees) */
	double MaxNormalAngle = 60.;

	/** Each pass ignores points at this distance from the mesh or further */
	double MaxPointDistance = TNumericLimits<double>::Max();

	/** Number of times to find the points outside the mesh and move its vertices. Later passes correct for the triangles' change of shape. */
	int32 NumPasses = 2;

	/** Optional. Vertices this returns true for are not moved. */
	TFunction<bool(int32 VertexID)> IsVertexFixedF;

	/** If true, the vertices of boundary edges are not moved. A boundary edge has only one triangle. */
	bool bFixBoundaryVertices = false;

	/**
	 * Optional. Scales the ContainFraction of the points measured against a triangle. From 0 to 1.
	 * A triangle with scale 0 is not moved for any point.
	 * A vertex of such a triangle is moved along the mean plane of its triangles with scale 0, then inward as needed so it is not outward from any of them.
	 */
	TFunction<double(int32 TriangleID)> TriangleContainScaleF;

	/**
	 * Applies to a vertex that TriangleContainScaleF keeps in the mean plane of its triangles with scale 0.
	 * A triangle within this angle of that plane does not move the vertex (in degrees). Its points near the vertex can stay outside.
	 * This prevents a plane-constrained vertex from attempting a very large lateral movement to contain a point.
	 */
	double MinAngleFromContainScaleZeroPlane = 30.;

	/** If true, Apply measures the points against the moved mesh and sets NumPointsOutside and MaxOutsideDistance. Takes about as long as one more pass. */
	bool bMeasureResult = false;

	/** Number of vertices moved by the last Apply */
	int32 NumMovedVertices = 0;

	/** Number of vertices the last Apply stopped at MaxOffset */
	int32 NumClampedVertices = 0;

	/** Number of vertices the last Apply stopped at MiterLimit */
	int32 NumMiterLimitedVertices = 0;

	/**
	 * Number of points the last Apply left outside the position set by their Margin and ContainFraction, as scaled by TriangleContainScaleF. Only set if bMeasureResult.
	 * Points with no facing triangle within MaxPointDistance are not counted.
	 */
	int32 NumPointsOutside = 0;

	/** Largest distance the last Apply left a point outside that position. Only set if bMeasureResult. */
	double MaxOutsideDistance = 0.;

	/** Moves the vertices of Mesh. GetPoint is called from multiple threads. */
	UE_API void Apply(FDynamicMesh3& Mesh, int32 NumPoints, TFunctionRef<FPoint(int32 PointIndex)> GetPoint);

	/**
	 * Finds the moved vertex positions for any triangle mesh. Edges of the mesh can have more than two triangles.
	 * GetPoint is called from multiple threads.
	 * @param OutPositions Moved position of each vertex of Mesh, indexed by vertex ID
	 */
	UE_API void Apply(const FTriangleMeshAdapterd& Mesh, TArray<FVector3d>& OutPositions, int32 NumPoints, TFunctionRef<FPoint(int32 PointIndex)> GetPoint);

private:
	// Connectivity has the edge and vertex triangle queries of FDynamicMesh3. A dynamic mesh is its own connectivity.
	template<typename MeshType, typename ConnType>
	void FindMovedPositions(const MeshType& Mesh, const ConnType& Connectivity, int32 NumPoints, TFunctionRef<FPoint(int32 PointIndex)> GetPoint, TArray<FVector3d>& OutPositions);
};

} // namespace UE::Geometry

#undef UE_API
