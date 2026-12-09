// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/JouleTriJac.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/TriGrads.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	/**
	 * CoevolveU freeze pass, one triangle per lane: field grads -> GN Jacobians -> corner grad d6 (into the
	 * v_cg slots) and the frozen 6x6 GN Hessian Q (36/tri). AreaW = 2*area; Dimless is the uniform scaling flag.
	 */
	static void CoevolveFreezeTri(const FSimd4 GMat[24], const FSimd4 Nrm[3], FSimd4 RVal, const FSimd4 Uu[8], const FSimd4 Uv[8], FSimd4 AreaW, int32 Dimless,
	                              int32 Extension, const FSimd4 Tu[3], const FSimd4 Tv[3],
	                              FSimd4 OutCu[8], FSimd4 OutCvv[8], FSimd4 OutQ[36])
	{
		FSimd4 gu[3];
		FSimd4 gv[3];
		TriGradsT(GMat, Uu, Uv, gu, gv);
		FSimd4 rA[3];
		FSimd4 rB[3];
		FSimd4 R9a[3];
		FSimd4 R9b[3];
		FSimd4 JA[3][6];
		FSimd4 JB[3][6];
		FSimd4 JRa[3][6];
		FSimd4 JRb[3][6];
		JouleTriJacT(Nrm, RVal, gu, gv, Dimless, Extension, Tu, Tv, rA, rB, R9a, R9b, JA, JB, JRa, JRb);
		FSimd4 D6[6];
		for (int32 k = 0; k < 6; ++k)
		{
			FSimd4 Sum = 0.0;
			for (int32 i = 0; i < 3; ++i)
			{
				Sum = Sum + JA[i][k] * rA[i] + JB[i][k] * rB[i] + JRa[i][k] * R9a[i] + JRb[i][k] * R9b[i];
			}
			D6[k] = AreaW * Sum;
		}
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			FSimd4 Cu = 0.0;
			FSimd4 Cv = 0.0;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				const FSimd4 Weight = GMat[Row * 8 + Corner];
				Cu = Cu + Weight * D6[Row];
				Cv = Cv + Weight * D6[3 + Row];
			}
			OutCu[Corner] = Cu;
			OutCvv[Corner] = Cv;
		}
		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				FSimd4 Sum = 0.0;
				for (int32 i = 0; i < 3; ++i)
				{
					Sum = Sum + JA[i][a] * JA[i][b] + JB[i][a] * JB[i][b] + JRa[i][a] * JRa[i][b] + JRb[i][a] * JRb[i][b];
				}
				OutQ[a * 6 + b] = AreaW * Sum;
			}
		}
	}

	/**
	 * Grad-only freeze, one triangle per lane: CoevolveFreezeTri with the Q half removed.
	 */
	static void CoevolveFreezeTriGradOnly(const FSimd4 GMat[24], const FSimd4 Nrm[3], FSimd4 RVal, const FSimd4 Uu[8], const FSimd4 Uv[8], FSimd4 AreaW, int32 Dimless,
	                                      int32 Extension, const FSimd4 Tu[3], const FSimd4 Tv[3],
	                                      FSimd4 OutCu[8], FSimd4 OutCvv[8])
	{
		FSimd4 gu[3];
		FSimd4 gv[3];
		TriGradsT(GMat, Uu, Uv, gu, gv);
		FSimd4 rA[3];
		FSimd4 rB[3];
		FSimd4 R9a[3];
		FSimd4 R9b[3];
		FSimd4 JA[3][6];
		FSimd4 JB[3][6];
		FSimd4 JRa[3][6];
		FSimd4 JRb[3][6];
		JouleTriJacT(Nrm, RVal, gu, gv, Dimless, Extension, Tu, Tv, rA, rB, R9a, R9b, JA, JB, JRa, JRb);
		FSimd4 D6[6];
		for (int32 k = 0; k < 6; ++k)
		{
			FSimd4 Sum = 0.0;
			for (int32 i = 0; i < 3; ++i)
			{
				Sum = Sum + JA[i][k] * rA[i] + JB[i][k] * rB[i] + JRa[i][k] * R9a[i] + JRb[i][k] * R9b[i];
			}
			D6[k] = AreaW * Sum;
		}
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			FSimd4 Cu = 0.0;
			FSimd4 Cv = 0.0;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				const FSimd4 Weight = GMat[Row * 8 + Corner];
				Cu = Cu + Weight * D6[Row];
				Cv = Cv + Weight * D6[3 + Row];
			}
			OutCu[Corner] = Cu;
			OutCvv[Corner] = Cv;
		}
	}
}
