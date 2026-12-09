// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

#include "HAL/Platform.h"

namespace JOULE
{
	struct FQuadric
	{
		double A00 = 0, A01 = 0, A02 = 0, A11 = 0, A12 = 0, A22 = 0;
		double B0 = 0, B1 = 0, B2 = 0;
		double C = 0;

		void Add(const FQuadric& Q)
		{
			A00 += Q.A00; A01 += Q.A01; A02 += Q.A02;
			A11 += Q.A11; A12 += Q.A12; A22 += Q.A22;
			B0 += Q.B0; B1 += Q.B1; B2 += Q.B2;
			C += Q.C;
		}

		/** E evaluated at Point */
		double Eval(const Vec3& Point) const
		{
			const double Ax = A00 * Point.x() + A01 * Point.y() + A02 * Point.z();
			const double Ay = A01 * Point.x() + A11 * Point.y() + A12 * Point.z();
			const double Az = A02 * Point.x() + A12 * Point.y() + A22 * Point.z();

			return Point.x() * Ax + Point.y() * Ay + Point.z() * Az
				- 2.0 * (B0 * Point.x() + B1 * Point.y() + B2 * Point.z()) + C;
		}
	};

	inline FQuadric ProbPlaneQuadric(const Vec3& NBar, const Vec3& PBar, double Sn2, double Sp2, double Weight)
	{
		const double DBar = NBar.dot(PBar);
		FQuadric Q;
		Q.A00 = Weight * (NBar.x() * NBar.x() + Sn2);
		Q.A01 = Weight * (NBar.x() * NBar.y());
		Q.A02 = Weight * (NBar.x() * NBar.z());
		Q.A11 = Weight * (NBar.y() * NBar.y() + Sn2);
		Q.A12 = Weight * (NBar.y() * NBar.z());
		Q.A22 = Weight * (NBar.z() * NBar.z() + Sn2);
		Q.B0 = Weight * (DBar * NBar.x() + Sn2 * PBar.x());
		Q.B1 = Weight * (DBar * NBar.y() + Sn2 * PBar.y());
		Q.B2 = Weight * (DBar * NBar.z() + Sn2 * PBar.z());
		Q.C = Weight * (DBar * DBar + Sn2 * PBar.squaredNorm() + Sp2 + 3.0 * Sn2 * Sp2);
		return Q;
	}

	struct FHeapEntry
	{
		double Cost;
		int32 A, B;
		uint32 VerA, VerB;

		/** Penalized re-tests this entry has had */
		uint32 Retry;

		/** The drain's commit count when a retry was queued; still equal at pop time, its verdict is too */
		uint32 CollapsesAtPush;
	};

	struct FHeapCompare
	{
		bool operator()(const FHeapEntry& Lhs, const FHeapEntry& Rhs) const
		{
			return Lhs.Cost > Rhs.Cost;
		}
	};
}
