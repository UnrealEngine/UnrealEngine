// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	/**
	 * Per-tri dense contraction for ApplyHsys (width-4; one triangle per lane): E6 = G*x over the u and v
	 * corner blocks (3x8), Q6 = Qt*E6 (frozen 6x6 GN Hessian), then scatter back through G^T (8x3).
	 */
	static FORCEINLINE void ApplyHsysTri(const FSimd4* GMat, const FSimd4* Qt, const FSimd4* Xu, const FSimd4* Xv, FSimd4* OutCu, FSimd4* OutCvv)
	{
		FSimd4 E6[6];
		for (int32 Row = 0; Row < 3; ++Row)
		{
			FSimd4 SumU = 0.0;
			FSimd4 SumV = 0.0;
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FSimd4 Weight = GMat[Row * 8 + Corner];
				SumU = SumU + Weight * Xu[Corner];
				SumV = SumV + Weight * Xv[Corner];
			}
			E6[Row] = SumU;
			E6[3 + Row] = SumV;
		}
		FSimd4 Q6[6];
		for (int32 Row = 0; Row < 6; ++Row)
		{
			FSimd4 Sum = 0.0;
			for (int32 Col = 0; Col < 6; ++Col)
			{
				Sum = Sum + Qt[Row * 6 + Col] * E6[Col];
			}
			Q6[Row] = Sum;
		}
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			FSimd4 Cu = 0.0;
			FSimd4 Cv = 0.0;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				const FSimd4 Weight = GMat[Row * 8 + Corner];
				Cu = Cu + Weight * Q6[Row];
				Cv = Cv + Weight * Q6[3 + Row];
			}
			OutCu[Corner] = Cu;
			OutCvv[Corner] = Cv;
		}
	}
}
