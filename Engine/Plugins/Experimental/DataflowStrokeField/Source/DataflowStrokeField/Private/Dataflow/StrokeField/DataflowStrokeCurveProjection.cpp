// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeCurveProjection.h"

#include "Dataflow/StrokeField/DataflowStrokeCurves.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Math/Ray.h"
#include "MeshQueries.h"
#include "Polyline3.h"
#include "Spatial/SpatialInterfaces.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Dataflow::StrokeCurves
{
	namespace Private
	{
		/**
		* Interpolated surface normal at a point inside a triangle.
		*
		* Taken from the normal overlay where there is one, since a face normal steps at every triangle
		* edge and that shows up as a kink in the shell a curve is lifted onto. The overlay is also what
		* decides whether two sides of a hard edge agree, which is what the re-snap guard reads.
		*/
		FVector3f GetSurfaceNormal(const UE::Geometry::FDynamicMesh3& InMesh, int32 InTriangleID, const FVector3d& InBaryCoords)
		{
			if (InMesh.HasAttributes())
			{
				if (const UE::Geometry::FDynamicMeshNormalOverlay* const Normals = InMesh.Attributes()->PrimaryNormals())
				{
					if (Normals->IsSetTriangle(InTriangleID))
					{
						const float BaryCoords[3] = { float(InBaryCoords.X), float(InBaryCoords.Y), float(InBaryCoords.Z) };
						float Interpolated[3] = { 0.0f, 0.0f, 0.0f };
						Normals->GetTriBaryInterpolate(InTriangleID, BaryCoords, Interpolated);

						const FVector3f Normal(Interpolated[0], Interpolated[1], Interpolated[2]);
						if (!Normal.IsNearlyZero())
						{
							return Normal.GetSafeNormal();
						}
					}
				}
			}

			if (InMesh.HasVertexNormals())
			{
				const FVector3f Normal(InMesh.GetTriBaryNormal(InTriangleID, InBaryCoords.X, InBaryCoords.Y, InBaryCoords.Z));
				if (!Normal.IsNearlyZero())
				{
					return Normal.GetSafeNormal();
				}
			}

			return FVector3f(InMesh.GetTriNormal(InTriangleID));
		}

		/** A curve carrying another's settings but none of its points. */
		FDataflowStrokeCurve MakeRunLike(const FDataflowStrokeCurve& InCurve)
		{
			FDataflowStrokeCurve Run;
			Run.Width = InCurve.Width;
			Run.Color = InCurve.Color;
			Run.CameraIndex = InCurve.CameraIndex;

			// Closure is restored afterwards, and only for a curve that came through in one piece.
			Run.bClosed = false;

			return Run;
		}

		/**
		* Fraction of the simplify tolerance that near coincident points are merged at.
		* A pen resting mid stroke emits a cluster of samples that carry no shape, and clearing them
		* before the deviation pass keeps the kept points evenly spread.
		*/
		constexpr float ClusterToleranceFraction = 0.25f;
	}

	bool ProjectRay(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector& InOrigin, const FVector& InDirection, FSurfacePoint& OutPoint)
	{
		const UE::Geometry::FDynamicMesh3* const Mesh = InSurfaceTree.GetMesh();
		if (!Mesh)
		{
			return false;
		}

		const FRay3d Ray(InOrigin, InDirection.GetSafeNormal());

		double RayParameter = 0.0;
		int32 TriangleID = INDEX_NONE;
		FVector3d BaryCoords = FVector3d::Zero();
		if (!InSurfaceTree.FindNearestHitTriangle(Ray, RayParameter, TriangleID, BaryCoords))
		{
			return false;
		}

		OutPoint.Position = FVector3f(Mesh->GetTriBaryPoint(TriangleID, BaryCoords.X, BaryCoords.Y, BaryCoords.Z));
		OutPoint.Normal = Private::GetSurfaceNormal(*Mesh, TriangleID, BaryCoords);

		return true;
	}

	bool ProjectRayMatchingNormal(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector& InOrigin, const FVector& InDirection,
		const FVector3f& InExpectedNormal, FSurfacePoint& OutPoint)
	{
		const UE::Geometry::FDynamicMesh3* const Mesh = InSurfaceTree.GetMesh();
		if (!Mesh)
		{
			return false;
		}

		const FRay3d Ray(InOrigin, InDirection.GetSafeNormal());

		TArray<MeshIntersection::FHitIntersectionResult> Hits;
		if (!InSurfaceTree.FindAllHitTriangles(Ray, Hits) || Hits.IsEmpty())
		{
			return false;
		}

		float BestAgreement = -2.0f;
		for (const MeshIntersection::FHitIntersectionResult& Hit : Hits)
		{
			const FVector3f Normal = Private::GetSurfaceNormal(*Mesh, Hit.TriangleId, Hit.BaryCoords);
			const float Agreement = FVector3f::DotProduct(Normal, InExpectedNormal);
			if (Agreement > BestAgreement)
			{
				BestAgreement = Agreement;
				OutPoint.Position = FVector3f(Mesh->GetTriBaryPoint(Hit.TriangleId, Hit.BaryCoords.X, Hit.BaryCoords.Y, Hit.BaryCoords.Z));
				OutPoint.Normal = Normal;
			}
		}

		return true;
	}

	bool SnapToSurface(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector3f& InPosition, const FVector3f& InNormal,
		float InSearchRadius, float InNormalThreshold, FSurfacePoint& OutPoint)
	{
		const UE::Geometry::FDynamicMesh3* const Mesh = InSurfaceTree.GetMesh();
		if (!Mesh)
		{
			return false;
		}

		UE::Geometry::IMeshSpatial::FQueryOptions Options;

		// Always a hard limit. Left unset the query defaults to the largest representable distance,
		// so a surface that has moved right away from a point would still capture it.
		Options.MaxDistance = double(FMath::Max(InSearchRadius, 0.0f));

		// Filtered inside the query rather than checked on the result, so what comes back is the
		// nearest triangle the point could plausibly have come from. Rejecting the nearest triangle
		// afterwards would drop a point whose own side of a thin shape sits just behind it.
		const FVector3f ExpectedNormal = InNormal.GetSafeNormal();
		Options.TriangleFilterF = [Mesh, &ExpectedNormal, InNormalThreshold](int32 InTriangleID)
			{
				return FVector3f::DotProduct(FVector3f(Mesh->GetTriNormal(InTriangleID)), ExpectedNormal) >= InNormalThreshold;
			};

		double NearestDistanceSquared = 0.0;
		const int32 TriangleID = InSurfaceTree.FindNearestTriangle(FVector3d(InPosition), NearestDistanceSquared, Options);
		if (TriangleID == INDEX_NONE)
		{
			return false;
		}

		const UE::Geometry::FDistPoint3Triangle3d Distance =
			UE::Geometry::TMeshQueries<UE::Geometry::FDynamicMesh3>::TriangleDistance(*Mesh, TriangleID, FVector3d(InPosition));

		OutPoint.Position = FVector3f(Distance.ClosestTrianglePoint);

		// Read back interpolated once the triangle is chosen: the filter works off face normals,
		// which step at every edge and would make the stored normal faceted.
		OutPoint.Normal = Private::GetSurfaceNormal(*Mesh, TriangleID, Distance.TriangleBaryCoords);

		return true;
	}

	bool FindNearestNormal(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		const FVector3f& InPosition, FVector3f& OutNormal)
	{
		const UE::Geometry::FDynamicMesh3* const Mesh = InSurfaceTree.GetMesh();
		if (!Mesh)
		{
			return false;
		}

		double NearestDistanceSquared = 0.0;
		const int32 TriangleID = InSurfaceTree.FindNearestTriangle(FVector3d(InPosition), NearestDistanceSquared);
		if (TriangleID == INDEX_NONE)
		{
			return false;
		}

		const UE::Geometry::FDistPoint3Triangle3d Distance =
			UE::Geometry::TMeshQueries<UE::Geometry::FDynamicMesh3>::TriangleDistance(*Mesh, TriangleID, FVector3d(InPosition));

		OutNormal = Private::GetSurfaceNormal(*Mesh, TriangleID, Distance.TriangleBaryCoords);

		return true;
	}

	void ReprojectCurves(const UE::Geometry::FDynamicMeshAABBTree3& InSurfaceTree,
		float InSearchRadius, float InNormalThreshold, FDataflowStrokeCurves& InOutCurves)
	{
		TArray<FDataflowStrokeCurve> Reprojected;
		Reprojected.Reserve(InOutCurves.Curves.Num());

		for (const FDataflowStrokeCurve& SourceCurve : InOutCurves.Curves)
		{
			const int32 NumSourcePoints = SourceCurve.Points.Num();

			FDataflowStrokeCurve Run = Private::MakeRunLike(SourceCurve);
			const int32 FirstRunIndex = Reprojected.Num();
			int32 NumRuns = 0;
			bool bDroppedAnyPoint = false;

			// Which source points the emitted runs actually begin and end at.
			//
			// A run of a single point is too short to carry a direction and is dropped, so a point
			// surviving the snap is not the same thing as a point reaching the drawing. The seam can
			// only be spliced back when the runs either side of it really are the curve's own ends.
			int32 RunStartSource = INDEX_NONE;
			int32 RunEndSource = INDEX_NONE;
			bool bFirstRunStartsCurve = false;
			bool bLastRunEndsCurve = false;

			auto EmitRun = [&Reprojected, &Run, &NumRuns, &RunStartSource, &RunEndSource,
				&bFirstRunStartsCurve, &bLastRunEndsCurve, NumSourcePoints, &SourceCurve]()
				{
					if (Run.IsValid())
					{
						bFirstRunStartsCurve = NumRuns == 0 ? RunStartSource == 0 : bFirstRunStartsCurve;
						bLastRunEndsCurve = RunEndSource == NumSourcePoints - 1;

						Reprojected.Add(MoveTemp(Run));
						++NumRuns;
					}

					Run = Private::MakeRunLike(SourceCurve);
					RunStartSource = INDEX_NONE;
					RunEndSource = INDEX_NONE;
				};

			for (int32 SourceIndex = 0; SourceIndex < NumSourcePoints; ++SourceIndex)
			{
				const FDataflowStrokeCurvePoint& SourcePoint = SourceCurve.Points[SourceIndex];

				FSurfacePoint Snapped;

				// A point carried past a gap was never on the surface, so snapping it would pull it
				// onto whatever the cast was refused for in the first place.
				const bool bKept = !SourcePoint.bOnSurface
					|| SnapToSurface(InSurfaceTree, SourcePoint.Position, SourcePoint.Normal,
						InSearchRadius, InNormalThreshold, Snapped);

				if (!bKept)
				{
					bDroppedAnyPoint = true;
					EmitRun();

					continue;
				}

				FDataflowStrokeCurvePoint& Point = Run.Points.AddDefaulted_GetRef();
				Point = SourcePoint;
				if (SourcePoint.bOnSurface)
				{
					Point.Position = Snapped.Position;
					Point.Normal = Snapped.Normal;
				}

				RunStartSource = RunStartSource == INDEX_NONE ? SourceIndex : RunStartSource;
				RunEndSource = SourceIndex;
			}

			EmitRun();

			if (!SourceCurve.bClosed || NumRuns == 0)
			{
				continue;
			}

			// A curve only still wraps if every point came through and nothing split it.
			if (!bDroppedAnyPoint && NumRuns == 1)
			{
				Reprojected.Last().bClosed = true;

				continue;
			}

			// The seam joined the last point back to the first, so when a wrap breaks somewhere in
			// the middle the two end runs are still one length of curve. Splicing them keeps the
			// segment that crossed the seam instead of leaving a gap the drawing never had.
			//
			// Only when the emitted runs really are the curve's own ends: otherwise the first and
			// last runs never met at the seam, and joining them would invent a segment across a gap
			// the drawing does not have.
			if (NumRuns >= 2 && bFirstRunStartsCurve && bLastRunEndsCurve)
			{
				FDataflowStrokeCurve& FirstRun = Reprojected[FirstRunIndex];
				FDataflowStrokeCurve LastRun = MoveTemp(Reprojected.Last());
				Reprojected.Pop();

				LastRun.Points.Append(MoveTemp(FirstRun.Points));
				FirstRun.Points = MoveTemp(LastRun.Points);
			}
		}

		InOutCurves.Curves = MoveTemp(Reprojected);
	}

	void SimplifyCurve(float InTolerance, FDataflowStrokeCurve& InOutCurve)
	{
		if (InTolerance <= 0.0f || InOutCurve.Points.Num() < 3)
		{
			return;
		}

		TArray<FVector3f> Positions;
		Positions.Reserve(InOutCurve.Points.Num());
		for (const FDataflowStrokeCurvePoint& Point : InOutCurve.Points)
		{
			Positions.Add(Point.Position);
		}

		UE::Geometry::FPolyline3f Polyline(Positions);

		TArray<int32> KeptIndices;
		Polyline.Simplify(InTolerance * Private::ClusterToleranceFraction, InTolerance, KeptIndices);

		if (KeptIndices.Num() < 2 || KeptIndices.Num() >= InOutCurve.Points.Num())
		{
			return;
		}

		TArray<FDataflowStrokeCurvePoint> Kept;
		Kept.Reserve(KeptIndices.Num());
		for (const int32 Index : KeptIndices)
		{
			if (InOutCurve.Points.IsValidIndex(Index))
			{
				Kept.Add(InOutCurve.Points[Index]);
			}
		}

		InOutCurve.Points = MoveTemp(Kept);

		// A wrap needs three points: with two, the seam and the span are the same segment and every
		// tangent along it cancels to zero.
		InOutCurve.bClosed = InOutCurve.bClosed && InOutCurve.Points.Num() >= 3;
	}
}
