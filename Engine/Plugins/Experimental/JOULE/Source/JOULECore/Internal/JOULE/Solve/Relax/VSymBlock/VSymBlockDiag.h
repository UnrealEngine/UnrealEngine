// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Core/Obj.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Topology/Health.h"

#include "HAL/Platform.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>

namespace JOULE
{
	inline constexpr double GDiagUvAreaEps = 1e-16;
	inline constexpr double GDiagRestTinyArea = 1e-12;
	inline constexpr double GDiagSliverAspect = 1e-3;
	inline constexpr double GDiagIllCondStiff = 1e10;
	
	inline void DiagnoseFactorFailure(const FMesh& Mesh, const char* Tag)
	{
		const int32 NV = Mesh.NumVerts();
		const int32 NF = Mesh.NumFaces();

		if (NF == 0)
		{
			JOULE_LOG(Display, Solve, "[%hs] factor-diag: empty mesh", Tag);
			return;
		}

		if (uint32 LoopCount = BoundaryLoopCount(Mesh); LoopCount != 1)
		{
			JOULE_LOG(Display, Solve, "[%hs] factor-diag: mesh has %u boundary loops", Tag, LoopCount);
			return;
		}
		
		const bool bHasUv = (Mesh.V.rows() == NV && Mesh.V.cols() == 2);

		const auto UvArea = [&](int32 Tri) -> double
		{
			const int32 i = Mesh.F(Tri, 0);
			const int32 j = Mesh.F(Tri, 1);
			const int32 k = Mesh.F(Tri, 2);
			return 0.5 * ((Mesh.V(j, 0) - Mesh.V(i, 0)) * (Mesh.V(k, 1) - Mesh.V(i, 1))
				- (Mesh.V(k, 0) - Mesh.V(i, 0)) * (Mesh.V(j, 1) - Mesh.V(i, 1)));
		};

		const auto RestArea = [&](int32 Tri) -> double
		{
			const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
			const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
			const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
			return Geometry::TriArea3(A, B, C);
		};

		const auto MaxEdge2 = [&](int32 Tri) -> double
		{
			const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
			const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
			const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
			return std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));
		};

		int32 Pos = 0;
		int32 Neg = 0;
		if (bHasUv)
		{
			for (int32 Tri = 0; Tri < NF; ++Tri)
			{
				const double SArea = UvArea(Tri);
				if (SArea > 0.0)
				{
					++Pos;
				}
				else if (SArea < 0.0)
				{
					++Neg;
				}
			}
		}

		const int32 Maj = (Pos >= Neg) ? 1 : -1;

		int32 Folds = 0;
		int32 UvNearZero = 0;
		int32 RestSliver = 0;
		int32 RestTiny = 0;
		double MinUv = std::numeric_limits<double>::max();
		double MinRest = std::numeric_limits<double>::max();
		double WorstStiff = 0.0;
		int32 MinRestTri = -1;
		int32 WorstStiffTri = -1;

		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			if (bHasUv)
			{
				const double SArea = UvArea(Tri);
				if (SArea * Maj < 0.0)
				{
					++Folds;
				}
				if (std::abs(SArea) < GDiagUvAreaEps)
				{
					++UvNearZero;
				}
				MinUv = std::min(MinUv, std::abs(SArea));
			}

			const double Ra = RestArea(Tri);
			if (Ra < MinRest)
			{
				MinRest = Ra;
				MinRestTri = Tri;
			}
			if (Ra < GDiagRestTinyArea)
			{
				++RestTiny;
			}

			const double Me2 = MaxEdge2(Tri);
			if (Me2 > 0.0 && Ra < GDiagSliverAspect * Me2)
			{
				++RestSliver;
			}

			const double Stiff = (Ra > 0.0) ? Me2 / (Ra * Ra) : std::numeric_limits<double>::max();
			if (Stiff > WorstStiff)
			{
				WorstStiff = Stiff;
				WorstStiffTri = Tri;
			}
		}

		// Boundary pinches + non-manifold edges.
		const FBoundaryReport Report = BuildBoundaryReport(UndirectedEdgeCounts(Mesh));
		const int32 NmEdge = static_cast<int32>(Report.NonManifoldEdges.size());
		const int32 Pinch = static_cast<int32>(Report.PinchVerts.size());

		JOULE_LOG(Display, Solve,
			"[%hs] factor-diag: V=%d F=%d | UV folds=%d nearzero=%d min|area|=%.2e | REST min=%.2e sliver(aspect)=%d tiny(<1e-12)=%d | worst SD stiffness (maxEdge^2/area^2)=%.2e | pinch=%d nm-edge=%d",
			Tag, NV, NF, Folds, UvNearZero, (MinUv == std::numeric_limits<double>::max() ? 0.0 : MinUv),
			MinRest, RestSliver, RestTiny, WorstStiff, Pinch, NmEdge);

		if (MinRestTri >= 0)
		{
			const Vec3 P = Mesh.VRest.row(Mesh.F(MinRestTri, 0));
			JOULE_LOG(Display, Solve, "Smallest REST tri %d: area=%.3e maxEdge=%.3e @ (%.4f %.4f %.4f)", //-V510 
				MinRestTri, MinRest, std::sqrt(MaxEdge2(MinRestTri)), P(0), P(1), P(2));
		}

		if (WorstStiffTri >= 0)
		{
			const double Asp = (MaxEdge2(WorstStiffTri) > 0.0) ? RestArea(WorstStiffTri) / MaxEdge2(WorstStiffTri) : 0.0;
			JOULE_LOG(Display, Solve, "Worst-conditioned REST tri %d: area=%.3e aspect(area/maxEdge^2)=%.3e stiffness=%.2e",
				WorstStiffTri, RestArea(WorstStiffTri), Asp, WorstStiff);
		}

		if (Folds > 0)
		{
			JOULE_LOG(Display, Solve, "VERDICT: FOLD -- %d inverted UV triangle(s) -> negative pivot (fix the fold source: sliver collapse / cut).",
				Folds);
		}
		else if (WorstStiff > GDiagIllCondStiff)
		{
			JOULE_LOG(Display, Solve,
				"VERDICT: ILL-CONDITIONING -- near-degenerate REST triangle (stiffness %.1e >> healthy ~1e6); collapse it, it is NOT a fold.",
				WorstStiff);
		}
		else if (Pinch > 0 || NmEdge > 0)
		{
			JOULE_LOG(Display, Solve, "VERDICT: NON-DISK -- %d pinch vert / %d non-manifold edge; repair topology upstream.", Pinch, NmEdge);
		}
		else
		{
			JOULE_LOG(Display, Solve, "VERDICT: unclear -- no fold, moderate conditioning, clean topology; inspect factor_failed_uv.obj.");
		}
	}

	inline void DumpFactorFailureObjs(const FMesh& Mesh, const char* Tag)
	{
		if (!IsJOULEDumpEnabled())
		{
			return;
		}

		static std::atomic<int32> FailSeq{0};
		const int32 Seq = FailSeq.fetch_add(1);

		char RestName[64];
		char UvName[64];
		std::snprintf(RestName, sizeof(RestName), "factor_failed_%03d.obj", Seq);
		std::snprintf(UvName, sizeof(UvName), "factor_failed_%03d_uv.obj", Seq);

		JOULE_LOG(Display, Solve, "[%hs] -> %hs (rest) + %hs", Tag, RestName, UvName);
		WriteObjDump(Mesh, RestName, /*bUseUV*/ false);
		WriteObjDump(Mesh, UvName, /*bUseUV*/ true);
	}
}
