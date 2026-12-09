// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace JOULE
{
	inline constexpr double GClosestSegmentEps = 1e-20;
	inline constexpr double GClosestAxisEps = 1e-24;
	inline constexpr int32 GBoxCorners = 8;
	inline constexpr int32 GBoxCornerBitX = 4;
	inline constexpr int32 GBoxCornerBitY = 2;
	inline constexpr int32 GBoxCornerBitZ = 1;

	struct FClosestHit
	{
		/** Closest surface point (rest space) */
		Vec3 Foot;

		/** |Q - Foot| */
		double Dist;

		/** Owning triangle */
		int32 Tri;
	};

	inline void ClosestOnTriangle(const Vec3& P, const Vec3& A, const Vec3& B, const Vec3& C, Vec3& OutFoot, Vec3& OutBary)
	{
		const Vec3 EdgeAB = B - A;
		const Vec3 EdgeAC = C - A;
		const Vec3 ToPFromA = P - A;
		const double D1 = EdgeAB.dot(ToPFromA);
		const double D2 = EdgeAC.dot(ToPFromA);

		const Vec3 ToPFromB = P - B;
		const double D3 = EdgeAB.dot(ToPFromB);
		const double D4 = EdgeAC.dot(ToPFromB);

		const Vec3 ToPFromC = P - C;
		const double D5 = EdgeAB.dot(ToPFromC);
		const double D6 = EdgeAC.dot(ToPFromC);

		const double VA = D3 * D6 - D5 * D4;
		const double VB = D5 * D2 - D1 * D6;
		const double VC = D1 * D4 - D3 * D2;

		double V;
		double W;

		if (D1 <= 0 && D2 <= 0)
		{
			// Vertex region A
			V = 0;
			W = 0;
		}
		else if (D3 >= 0 && D4 <= D3)
		{
			// Vertex region B
			V = 1;
			W = 0;
		}
		else if (D6 >= 0 && D5 <= D6)
		{
			// Vertex region C
			V = 0;
			W = 1;
		}
		else if (VC <= 0 && D1 >= 0 && D3 <= 0)
		{
			// Edge region AB
			const double Den = D1 - D3;
			V = Den != 0 ? D1 / Den : 0.0;
			W = 0;
		}
		else if (VB <= 0 && D2 >= 0 && D6 <= 0)
		{
			// Edge region AC
			const double Den = D2 - D6;
			V = 0;
			W = Den != 0 ? D2 / Den : 0.0;
		}
		else if (VA <= 0 && (D4 - D3) >= 0 && (D5 - D6) >= 0)
		{
			// Edge region BC
			const double Den = (D4 - D3) + (D5 - D6);
			const double T = Den != 0 ? (D4 - D3) / Den : 0.0;
			V = 1 - T;
			W = T;
		}
		else
		{
			// Face interior
			const double Denom = VA + VB + VC;
			V = VB / Denom;
			W = VC / Denom;
		}

		OutFoot = A + V * EdgeAB + W * EdgeAC;
		OutBary = Vec3(1 - V - W, V, W);
	}

	inline double ClosestSegmentsDistance2(const Vec3& P1, const Vec3& Q1, const Vec3& P2, const Vec3& Q2)
	{
		const Vec3 D1 = Q1 - P1;
		const Vec3 D2 = Q2 - P2;
		const Vec3 R = P1 - P2;
		const double A = D1.dot(D1);
		const double E = D2.dot(D2);
		const double F = D2.dot(R);
		if (A <= GClosestSegmentEps && E <= GClosestSegmentEps)
		{
			return R.squaredNorm();
		}

		if (A <= GClosestSegmentEps)
		{
			return (P1 - (P2 + D2 * std::min(1.0, std::max(0.0, F / E)))).squaredNorm();
		}

		const double C = D1.dot(R);
		if (E <= GClosestSegmentEps)
		{
			return ((P1 + D1 * std::min(1.0, std::max(0.0, -C / A))) - P2).squaredNorm();
		}

		// Both segments proper: the unconstrained closest pair, then the parameter that left its range is
		// clamped and the other recomputed against it
		const double B = D1.dot(D2);
		const double Denom = A * E - B * B;
		double S = Denom != 0.0 ? std::min(1.0, std::max(0.0, (B * F - C * E) / Denom)) : 0.0;
		double T = (B * S + F) / E;
		if (T < 0.0)
		{
			T = 0.0;
			S = std::min(1.0, std::max(0.0, -C / A));
		}
		else if (T > 1.0)
		{
			T = 1.0;
			S = std::min(1.0, std::max(0.0, (B - C) / A));
		}

		return ((P1 + D1 * S) - (P2 + D2 * T)).squaredNorm();
	}

	inline bool AxisSeparatesBox(const Vec3& Axis, const Vec3& V0, const Vec3& V1, const Vec3& V2, const Vec3& Half)
	{
		const double P0 = Axis.dot(V0);
		const double P1 = Axis.dot(V1);
		const double P2 = Axis.dot(V2);
		const double Reach = Half.x() * std::abs(Axis.x()) + Half.y() * std::abs(Axis.y()) + Half.z() * std::abs(Axis.z());

		return std::min(P0, std::min(P1, P2)) > Reach || std::max(P0, std::max(P1, P2)) < -Reach;
	}

	inline bool TriangleOverlapsBox(const Vec3& Min, const Vec3& Max, const Vec3& A, const Vec3& B, const Vec3& C)
	{
		const Vec3 Centre = 0.5 * (Min + Max);
		const Vec3 Half = 0.5 * (Max - Min);
		const Vec3 V0 = A - Centre;
		const Vec3 V1 = B - Centre;
		const Vec3 V2 = C - Centre;
		const Vec3 Edge[3] = { V1 - V0, V2 - V1, V0 - V2 };

		// Separating axes: the box axes, their cross products with the triangle edges, then the triangle normal
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (AxisSeparatesBox(Vec3::Unit(Axis), V0, V1, V2, Half))
			{
				return false;
			}

			for (int32 Side = 0; Side < 3; ++Side)
			{
				const Vec3 Cross = Vec3::Unit(Axis).cross(Edge[Side]);
				if (Cross.squaredNorm() > GClosestAxisEps && AxisSeparatesBox(Cross, V0, V1, V2, Half))
				{
					return false;
				}
			}
		}

		const Vec3 Normal = Edge[0].cross(Edge[1]);

		return Normal.squaredNorm() <= GClosestAxisEps || !AxisSeparatesBox(Normal, V0, V1, V2, Half);
	}

	inline double TriangleBoxDistance2(const Vec3& Min, const Vec3& Max, const Vec3& A, const Vec3& B, const Vec3& C)
	{
		if (TriangleOverlapsBox(Min, Max, A, B, C))
		{
			return 0.0;
		}

		// Apart, the closest pair is a triangle vertex against the box, a box corner against the triangle or a
		// triangle edge against a box edge
		const Vec3 V[3] = { A, B, C };
		double Best = std::numeric_limits<double>::max();
		for (int32 i = 0; i < 3; ++i)
		{
			Best = std::min(Best, (V[i] - V[i].cwiseMax(Min).cwiseMin(Max)).squaredNorm());
		}

		Vec3 Corner[GBoxCorners];
		for (int32 c = 0; c < GBoxCorners; ++c)
		{
			Corner[c] = Vec3((c & GBoxCornerBitX) ? Max.x() : Min.x(), (c & GBoxCornerBitY) ? Max.y() : Min.y(), (c & GBoxCornerBitZ) ? Max.z() : Min.z());

			Vec3 Foot;
			Vec3 Bary;
			ClosestOnTriangle(Corner[c], A, B, C, Foot, Bary);
			Best = std::min(Best, (Corner[c] - Foot).squaredNorm());
		}

		for (int32 c = 0; c < GBoxCorners; ++c)
		{
			for (int32 Bit = GBoxCornerBitZ; Bit <= GBoxCornerBitX; Bit <<= 1)
			{
				if (c & Bit)
				{
					continue;
				}

				for (int32 i = 0; i < 3; ++i)
				{
					Best = std::min(Best, ClosestSegmentsDistance2(Corner[c], Corner[c | Bit], V[i], V[(i + 1) % 3]));
				}
			}
		}

		return Best;
	}

	inline FClosestHit ClosestPointUv(const MatX& Rest, const MatXi& F, const Vec3& Q)
	{
		FClosestHit Hit;
		Hit.Dist = std::numeric_limits<double>::infinity();
		Hit.Tri = -1;

		Vec3 BestFoot = Vec3::Zero();

		for (int32 Tri = 0; Tri < F.rows(); ++Tri)
		{
			const Vec3 A = Rest.row(F(Tri, 0)).transpose();
			const Vec3 B = Rest.row(F(Tri, 1)).transpose();
			const Vec3 C = Rest.row(F(Tri, 2)).transpose();

			Vec3 Foot;
			Vec3 Bary;
			ClosestOnTriangle(Q, A, B, C, Foot, Bary);

			const double Dist = (Q - Foot).norm();
			if (Dist < Hit.Dist)
			{
				Hit.Dist = Dist;
				Hit.Tri = Tri;
				BestFoot = Foot;
			}
		}

		Hit.Foot = BestFoot;

		return Hit;
	}
}
