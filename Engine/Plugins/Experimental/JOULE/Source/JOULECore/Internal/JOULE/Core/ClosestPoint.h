// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <limits>

namespace JOULE
{
	struct FClosestHit
	{
		/** Barycentric-interpolated UV at the foot (from V) */
		Vec2 Uv;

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

	inline FClosestHit ClosestPointUv(const MatX& Rest, const MatXi& F, const MatX& V, const Vec3& Q)
	{
		FClosestHit Hit;
		Hit.Dist = std::numeric_limits<double>::infinity();
		Hit.Tri = -1;

		Vec3 BestBary = Vec3::Zero();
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
				BestBary = Bary;
				BestFoot = Foot;
			}
		}

		Hit.Foot = BestFoot;

		Vec2 Uv = Vec2::Zero();
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Uv += BestBary(Corner) * V.row(F(Hit.Tri, Corner)).transpose();
		}

		Hit.Uv = Uv;

		return Hit;
	}
}
