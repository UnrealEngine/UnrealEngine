// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/Relax/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	static FORCEINLINE void TriGradsT(const FSimd4 GMat[24], const FSimd4 Uu[8], const FSimd4 Uv[8], FSimd4 gu[3], FSimd4 gv[3])
	{
		for (int32 Row = 0; Row < 3; ++Row)
		{
			FSimd4 SumU = 0.0;
			FSimd4 SumV = 0.0;
			
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FSimd4 Weight = GMat[Row * 8 + Corner];
				SumU = SumU + Weight * Uu[Corner];
				SumV = SumV + Weight * Uv[Corner];
			}
			
			gu[Row] = SumU;
			gv[Row] = SumV;
		}
	}
}
