// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FSdGradTriOut
	{
		FSimd4 Cx0;
		FSimd4 Cy0;
		FSimd4 Cx1;
		FSimd4 Cy1;
		FSimd4 Cx2;
		FSimd4 Cy2;
	};

	static FORCEINLINE FSdGradTriOut SdGradTriKernel(FSimd4 u1x, FSimd4 u1y, FSimd4 u2x, FSimd4 u2y, FSimd4 u3x, FSimd4 u3y,
	                                                    FSimd4 Asq, FSimd4 e0, FSimd4 e1d, FSimd4 e01, FSimd4 w)
	{
		const FSimd4 a2x = u2x - u1x;
		const FSimd4 a2y = u2y - u1y;
		const FSimd4 a3x = u3x - u1x;
		const FSimd4 a3y = u3y - u1y;
		const FSimd4 aU = 0.5 * (a2x * a3y - a2y * a3x);
		const FSimd4 left = 1.0 + Asq / (aU * aU);
		const FSimd4 right = ((a3x * a3x + a3y * a3y) * e0 + (a2x * a2x + a2y * a2y) * e1d) / (4.0 * Asq)
			- (a3x * a2x + a3y * a2y) * e01 / (2.0 * Asq);
		const FSimd4 areaRatio = Asq / (aU * aU * aU);
		const FSimd4 o1x = u3y - u2y;
		const FSimd4 o1y = -(u3x - u2x);
		const FSimd4 o2x = u1y - u3y;
		const FSimd4 o2y = -(u1x - u3x);
		const FSimd4 o3x = u2y - u1y;
		const FSimd4 o3y = -(u2x - u1x);
		const FSimd4 dL1x = areaRatio * o1x;
		const FSimd4 dL1y = areaRatio * o1y;
		const FSimd4 dL2x = areaRatio * o2x;
		const FSimd4 dL2y = areaRatio * o2y;
		const FSimd4 dL3x = areaRatio * o3x;
		const FSimd4 dL3y = areaRatio * o3y;
		const FSimd4 inv2 = 1.0 / (2.0 * Asq);
		const FSimd4 dR1x = ((e01 - e0) * a3x + (e01 - e1d) * a2x) * inv2;
		const FSimd4 dR1y = ((e01 - e0) * a3y + (e01 - e1d) * a2y) * inv2;
		const FSimd4 dR2x = (e1d * a2x - e01 * a3x) * inv2;
		const FSimd4 dR2y = (e1d * a2y - e01 * a3y) * inv2;
		const FSimd4 dR3x = (e0 * a3x - e01 * a2x) * inv2;
		const FSimd4 dR3y = (e0 * a3y - e01 * a2y) * inv2;
		FSdGradTriOut Out;
		Out.Cx0 = w * (dL1x * right + dR1x * left);
		Out.Cy0 = w * (dL1y * right + dR1y * left);
		Out.Cx1 = w * (dL2x * right + dR2x * left);
		Out.Cy1 = w * (dL2y * right + dR2y * left);
		Out.Cx2 = w * (dL3x * right + dR3x * left);
		Out.Cy2 = w * (dL3y * right + dR3y * left);
		return Out;
	}
}
