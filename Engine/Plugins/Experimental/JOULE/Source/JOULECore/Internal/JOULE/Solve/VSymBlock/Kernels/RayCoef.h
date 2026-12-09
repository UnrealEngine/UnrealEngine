// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

#include <limits>

namespace JOULE
{
	static constexpr double GHugeDouble = std::numeric_limits<double>::infinity();
	
	struct FRayCoefOut
	{
		FSimd4 C0;
		FSimd4 C1;
		FSimd4 C2;
		FSimd4 C3;
		FSimd4 C4;
		FSimd4 C5;
		FSimd4 C6;
		FSimd4 C7;
		FSimd4 Root;
	};

	static FORCEINLINE FRayCoefOut RayCoefKernel(FSimd4 u1x, FSimd4 u1y, FSimd4 u2x, FSimd4 u2y, FSimd4 u3x, FSimd4 u3y,
	                                                FSimd4 d1x, FSimd4 d1y, FSimd4 d2x, FSimd4 d2y, FSimd4 d3x, FSimd4 d3y,
	                                                FSimd4 Asq, FSimd4 e0, FSimd4 e1d, FSimd4 e01, FSimd4 w, FSimd4 tol)
	{
		const FSimd4 a2x = u2x - u1x;
		const FSimd4 a2y = u2y - u1y;
		const FSimd4 a3x = u3x - u1x;
		const FSimd4 a3y = u3y - u1y;
		const FSimd4 v2x = d2x - d1x;
		const FSimd4 v2y = d2y - d1y;
		const FSimd4 v3x = d3x - d1x;
		const FSimd4 v3y = d3y - d1y;
		const FSimd4 qa = v2x * v3y - v2y * v3x;
		const FSimd4 qb = a2x * v3y - a2y * v3x + v2x * a3y - v2y * a3x;
		const FSimd4 qc = a2x * a3y - a2y * a3x;
		const FSimd4 n3_0 = a3x * a3x + a3y * a3y;
		const FSimd4 n3_1 = 2.0 * (a3x * v3x + a3y * v3y);
		const FSimd4 n3_2 = v3x * v3x + v3y * v3y;
		const FSimd4 n2_0 = a2x * a2x + a2y * a2y;
		const FSimd4 n2_1 = 2.0 * (a2x * v2x + a2y * v2y);
		const FSimd4 n2_2 = v2x * v2x + v2y * v2y;
		const FSimd4 dp_0 = a3x * a2x + a3y * a2y;
		const FSimd4 dp_1 = a3x * v2x + a3y * v2y + v3x * a2x + v3y * a2y;
		const FSimd4 dp_2 = v3x * v2x + v3y * v2y;
		const FSimd4 f4 = 1.0 / (4.0 * Asq);
		const FSimd4 f2 = 1.0 / (2.0 * Asq);
		
		FRayCoefOut O;
		O.C0 = (n3_0 * e0 + n2_0 * e1d) * f4 - dp_0 * e01 * f2;
		O.C1 = (n3_1 * e0 + n2_1 * e1d) * f4 - dp_1 * e01 * f2;
		O.C2 = (n3_2 * e0 + n2_2 * e1d) * f4 - dp_2 * e01 * f2;
		O.C3 = qa;
		O.C4 = qb;
		O.C5 = qc;
		O.C6 = w;
		O.C7 = Asq;

		// Injective ray root. Branchless replica of the original if/else-if cascade
		const FSimd4 A = qa;
		const FSimd4 B = qb;
		const FSimd4 C = qc + tol;
		const FSimd4 delta = B * B - 4.0 * A * C;
		const FSimd4 sq = VSqrt(VSelect(delta > 0.0, delta, 0.0));
		
		// Cases 1 (A>0,B<0,delta>=0) and 2 (A<0,B<0)
		const FSimd4 candAB = 2.0 * C / (-B + sq);
		
		// Case 3 (A<0,B>=0)
		const FSimd4 candA = (-B - sq) / (2.0 * A);
		
		// Case 4 (A==0,B<0)
		const FSimd4 candB = -C / B;
		
		const auto m1 = MaskAnd(MaskAnd(A > 0.0, B < 0.0), delta >= 0.0);
		const auto m2 = MaskAnd(A < 0.0, B < 0.0);
		const auto m3 = MaskAnd(A < 0.0, B >= 0.0);
		const auto m4 = MaskAnd(A == 0.0, B < 0.0);
		
		FSimd4 Bad = GHugeDouble;
		Bad = VSelect(m4, candB, Bad);
		Bad = VSelect(m3, candA, Bad);
		Bad = VSelect(m2, candAB, Bad);
		Bad = VSelect(m1, candAB, Bad);
		
		O.Root = VSelect(Bad > 0.0, Bad, GHugeDouble);
		return O;
	}

	/** Width-4 ladder energy (one triangle per lane); the step s is uniform across the batch (broadcast) */
	static FORCEINLINE FSimd4 TriEnergyAtT(const FSimd4* Coef, FSimd4 Step)
	{
		const FSimd4 Q = Coef[5] + Coef[4] * Step + Coef[3] * Step * Step;
		const FSimd4 R = Coef[0] + Coef[1] * Step + Coef[2] * Step * Step;
		return Coef[6] * (1.0 + 4.0 * Coef[7] / (Q * Q)) * R;
	}
}
