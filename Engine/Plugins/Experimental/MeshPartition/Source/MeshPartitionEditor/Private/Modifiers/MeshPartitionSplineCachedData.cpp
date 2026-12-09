// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modifiers/MeshPartitionSplineCachedData.h"
#include "CleaningOps/RemeshMeshOp.h"
#include "CompGeom/PolygonTriangulation.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "TriangleTypes.h"

namespace UE::MeshPartition
{
namespace SplineCachedDataLocals
{
	TUniquePtr<Geometry::FRemeshMeshOp> CreateRemeshingOperator(const FSplineCachedSurfaceData& CachedData, double TargetEdgeLength)
	{
		using namespace Geometry;

		TUniquePtr<FRemeshMeshOp> Op = MakeUnique<FRemeshMeshOp>();

		Op->RemeshType = ERemeshType::Standard;
		Op->TargetEdgeLength = TargetEdgeLength;
		Op->bCollapses = true;
		Op->bDiscardAttributes = true;
		Op->bFlips = true;
		Op->bPreserveSharpEdges = true;
		// Interior splits can never satisfy the target next to long unsplittable boundary edges, and splitting the polyline keeps its shape
		Op->MeshBoundaryConstraint = EEdgeRefineFlags::SplitsOnly;
		Op->GroupBoundaryConstraint = EEdgeRefineFlags::NoConstraint;
		Op->MaterialBoundaryConstraint = EEdgeRefineFlags::NoConstraint;
		Op->bPreventNormalFlips = true;
		Op->bPreventTinyTriangles = true;
		Op->bHandleDegenerateTriangles = true;
		Op->bReproject = true;
		Op->bReprojectConstraints = false;
		Op->BoundaryCornerAngleThreshold = 45.0;
		Op->bSplits = true;
		Op->RemeshIterations = 20;
		Op->MaxRemeshIterations = 20;
		Op->ExtraProjectionIterations = 5;
		Op->SmoothingStrength = 0.25;
		Op->SmoothingType = ERemeshSmoothingType::Uniform;

		Op->SetTransform(FTransform::Identity);
		Op->OriginalMesh = CachedData.MeshedLoop;
		Op->OriginalMeshSpatial = CachedData.MeshedLoopSpatial;

		Op->ProjectionTarget = nullptr;
		Op->ProjectionTargetSpatial = nullptr;

		return Op;
	}
} // namespace SplineCachedDataLocals

bool BuildMeshedLoop(FSplineCachedSurfaceData& CachedData, const TArray<FVector3d>& WorldLoopPoints, const FTransform& SplineTransform, double NumTriTarget)
{
	using namespace Geometry;

	// Closed-spline polylines end with a copy of their first point
	if (WorldLoopPoints.Num() < 4)
	{
		return false;
	}
	const TConstArrayView<FVector3d> LoopPoints(WorldLoopPoints.GetData(), WorldLoopPoints.Num() - 1);

	TArray<FIndex3i> Tris;
	PolygonTriangulation::TriangulateSimplePolygon<double>(LoopPoints, Tris);

	if (Tris.Num() == 0)
	{
		return false;
	}

	CachedData.MeshedLoop = MakeShared<FDynamicMesh3>();
	double Perimeter = 0;
	FVector3d PrevLocalPoint = SplineTransform.InverseTransformPosition(LoopPoints.Last());
	for (const FVector3d& WorldPoint : LoopPoints)
	{
		const FVector3d LocalPoint = SplineTransform.InverseTransformPosition(WorldPoint);
		Perimeter += FVector3d::Distance(PrevLocalPoint, LocalPoint);
		PrevLocalPoint = LocalPoint;
		CachedData.MeshedLoop->AppendVertex(LocalPoint);
	}
	double Area = 0;
	for (const FIndex3i& Triangle : Tris)
	{
		const int32 TriangleID = CachedData.MeshedLoop->AppendTriangle(Triangle);
		Area += CachedData.MeshedLoop->GetTriArea(TriangleID);
	}

	CachedData.MeshedLoopSpatial = MakeShared<FDynamicMeshAABBTree3>(CachedData.MeshedLoop.Get());

	// Perimeter floor bounds the split count for near-zero-area loops
	const double TargetEdgeLength = FMath::Max(TriangleUtil::EquilateralEdgeLengthForArea(Area / NumTriTarget), Perimeter / (4.0 * NumTriTarget));
	const TUniquePtr<FRemeshMeshOp> RemeshOperator = SplineCachedDataLocals::CreateRemeshingOperator(CachedData, TargetEdgeLength);
	RemeshOperator->CalculateResult(nullptr);
	if (RemeshOperator->GetResultInfo().Result == EGeometryResultType::Success)
	{
		CachedData.MeshedLoop->Copy(*RemeshOperator->ExtractResult());
		CachedData.MeshedLoopSpatial->Build();
	}
	return true;
}
} // namespace UE::MeshPartition
