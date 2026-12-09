// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/Platform.h"
#include "Containers/Array.h"

#include <utility>
#include <vector>

namespace JOULE::Geometry
{
	inline constexpr double GTinyDenom = 1e-300;
	inline constexpr int32 GClipMaxPoints = 9;
	inline constexpr double GWellShapedAreaRel = 1e-3;

	inline double TriArea3(const Vec3& A, const Vec3& B, const Vec3& C)
	{
		return 0.5 * (B - A).cross(C - A).norm();
	}

	inline double AreaUV(const Vec2& U2m1, const Vec2& U3m1)
	{
		return 0.5 * (U2m1.x() * U3m1.y() - U2m1.y() * U3m1.x());
	}

	inline void ClipTriangleToVoxel(const Vec3& A, const Vec3& B, const Vec3& C,
	                                const Vec3& Min, const Vec3& Max, std::vector<Vec3>& OutPoints)
	{
		TArray<Vec3, TInlineAllocator<GClipMaxPoints>> Poly = { A, B, C };
		TArray<Vec3, TInlineAllocator<GClipMaxPoints>> Work;

		constexpr double SnapEps = 1e-9;

		for (int32 Axis = 0; Axis < 3 && !Poly.IsEmpty(); ++Axis)
		{
			for (int32 Side = 0; Side < 2; ++Side)
			{
				if (Poly.IsEmpty())
				{
					break;
				}

				const double Sign = (Side == 0) ? 1.0 : -1.0;
				const double Boundary = (Side == 0) ? Max[Axis] : -Min[Axis];

				Work.Reset();
				const int32 Num = Poly.Num();

				for (int32 i = 0; i < Num; ++i)
				{
					const Vec3& Cur = Poly[i];
					const Vec3& Next = Poly[(i + 1) % Num];
					const double Dist = Sign * Cur[Axis] - Boundary;
					const double DistNext = Sign * Next[Axis] - Boundary;

					if (Dist <= 0.0)
					{
						Work.Add(Cur);
					}

					if (Dist * DistNext < 0.0)
					{
						// Sort endpoints by cut-axis coord before the lerp, so the result is
						// edge-direction stable
						const Vec3* From = &Cur;
						const Vec3* To = &Next;
						double DistFrom = Dist;
						double DistTo = DistNext;
						if ((*To)[Axis] < (*From)[Axis])
						{
							std::swap(From, To);
							std::swap(DistFrom, DistTo);
						}

						const double T = DistFrom / (DistFrom - DistTo);
						if (T < SnapEps)
						{
							Work.Add(*From);
						}
						else if (T > 1.0 - SnapEps)
						{
							Work.Add(*To);
						}
						else
						{
							Work.Add(*From + (*To - *From) * T);
						}
					}
				}

				Swap(Poly, Work);
			}
		}

		for (const Vec3& Point : Poly)
		{
			OutPoints.push_back(Point);
		}
	}

	/**
	 * Barycentric coordinates (u,v,w) of P projected onto triangle (A,B,C). Scale-invariant degeneracy
	 * guard; returns (1,0,0) for a degenerate triangle.
	 */
	inline Vec3 GetBarycentrics(const Vec3& P, const Vec3& A, const Vec3& B, const Vec3& C)
	{
		const Vec3 EdgeAB = B - A;
		const Vec3 EdgeAC = C - A;
		const Vec3 ToP = P - A;

		const double DotABAB = EdgeAB.dot(EdgeAB);
		const double DotABAC = EdgeAB.dot(EdgeAC);
		const double DotACAC = EdgeAC.dot(EdgeAC);
		const double DotPAB = ToP.dot(EdgeAB);
		const double DotPAC = ToP.dot(EdgeAC);

		const double Denom = DotABAB * DotACAC - DotABAC * DotABAC;
		const double NormSq = DotABAB * DotACAC;
		if (NormSq <= 0.0 || Denom < 1e-12 * NormSq)
		{
			return Vec3(1.0, 0.0, 0.0);
		}

		const double V = (DotACAC * DotPAB - DotABAC * DotPAC) / Denom;
		const double W = (DotABAB * DotPAC - DotABAC * DotPAB) / Denom;

		return Vec3(1.0 - V - W, V, W);
	}

	/**
	 * UV of point P on source triangle (A, B, C) via barycentric interpolation. Exact: the map is
	 * piecewise-linear per triangle, so an interpolated corner carries the same UV the parent's map
	 * already assigned to that point.
	 */
	inline Vec2 BaryUv(const Vec3& P, const Vec3& A, const Vec3& B, const Vec3& C,
	                   const Vec2& Ua, const Vec2& Ub, const Vec2& Uc)
	{
		const Vec3 Bc = GetBarycentrics(P, A, B, C);
		return Vec2(Bc(0) * Ua(0) + Bc(1) * Ub(0) + Bc(2) * Uc(0),
		            Bc(0) * Ua(1) + Bc(1) * Ub(1) + Bc(2) * Uc(1));
	}
}
