// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FSimd2x2
	{
		FSimd4 M00;
		FSimd4 M01;
		FSimd4 M10;
		FSimd4 M11;
	};

	static FSimd2x2 Outer22(FSimd4 Ax, FSimd4 Ay, FSimd4 Bx, FSimd4 By)
	{
		return {Ax * Bx, Ax * By, Ay * Bx, Ay * By};
	}

	static void SdHess6AssembleT(FSimd4 u1x, FSimd4 u1y, FSimd4 u2x, FSimd4 u2y, FSimd4 u3x, FSimd4 u3y, FSimd4 Asq, FSimd4 e0db, FSimd4 e1db, FSimd4 e01db, FSimd4 w, FSimd4 H[6][6])
	{
		const FSimd4 a1x = u2x - u1x;
		const FSimd4 a1y = u2y - u1y;
		const FSimd4 b1x = u3x - u1x;
		const FSimd4 b1y = u3y - u1y;

		const FSimd4 aU = 0.5 * VFma(a1x, b1y, -(a1y * b1x));
		const FSimd4 areaRatio = Asq / (aU * aU * aU);
		const FSimd4 dArm = 1.5 * areaRatio / aU;
		const FSimd4 left = 1.0 + Asq / (aU * aU);
		const FSimd4 rNum = VFma(VFma(b1x, b1x, b1y * b1y), e0db, VFma(a1x, a1x, a1y * a1y) * e1db);
		const FSimd4 right = VFnma(VFma(b1x, a1x, b1y * a1y), e01db, rNum / 2.0);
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
		const FSimd4 dR1x = VFma(e01db - e0db, b1x, (e01db - e1db) * a1x);
		const FSimd4 dR1y = VFma(e01db - e0db, b1y, (e01db - e1db) * a1y);
		const FSimd4 dR2x = VFma(e1db, a1x, -(e01db * b1x));
		const FSimd4 dR2y = VFma(e1db, a1y, -(e01db * b1y));
		const FSimd4 dR3x = VFma(e0db, b1x, -(e01db * a1x));
		const FSimd4 dR3y = VFma(e0db, b1y, -(e01db * a1y));
		
		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				H[a][b] = 0.0;
			}
		}
		
		FSimd4 s00;
		FSimd4 s01;
		FSimd4 s10;
		FSimd4 s11;
		FSimd2x2 T = Outer22(o1x, o1y, o1x, o1y);
		s00 = dArm * T.M00 * right;
		s01 = dArm * T.M01 * right;
		s10 = dArm * T.M10 * right;
		s11 = dArm * T.M11 * right;
		T = Outer22(dL1x, dL1y, dR1x, dR1y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		T = Outer22(dR1x, dR1y, dL1x, dL1y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		{
			const FSimd4 dd = VFnma(2.0, e01db, e0db + e1db) * left;
			s00 += dd;
			s11 += dd;
		}
		H[0][0] = w * s00;
		H[0][1] = w * s01;
		H[1][0] = w * s10;
		H[1][1] = w * s11;
		T = Outer22(o1x, o1y, o2x, o2y);
		s00 = dArm * T.M00 * right;
		s01 = dArm * T.M01 * right;
		s10 = dArm * T.M10 * right;
		s11 = dArm * T.M11 * right;
		s01 = VFma(-areaRatio, right, s01);
		s10 = VFma(areaRatio, right, s10);
		T = Outer22(dL1x, dL1y, dR2x, dR2y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		T = Outer22(dR1x, dR1y, dL2x, dL2y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		{
			const FSimd4 dd = (e01db - e1db) * left;
			s00 += dd;
			s11 += dd;
		}
		H[0][2] = w * s00;
		H[0][3] = w * s01;
		H[1][2] = w * s10;
		H[1][3] = w * s11;
		T = Outer22(o1x, o1y, o3x, o3y);
		s00 = dArm * T.M00 * right;
		s01 = dArm * T.M01 * right;
		s10 = dArm * T.M10 * right;
		s11 = dArm * T.M11 * right;
		s01 = VFma(areaRatio, right, s01);
		s10 = VFma(-areaRatio, right, s10);
		T = Outer22(dL1x, dL1y, dR3x, dR3y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		T = Outer22(dR1x, dR1y, dL3x, dL3y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		{
			const FSimd4 dd = (e01db - e0db) * left;
			s00 += dd;
			s11 += dd;
		}
		H[0][4] = w * s00;
		H[0][5] = w * s01;
		H[1][4] = w * s10;
		H[1][5] = w * s11;
		T = Outer22(o2x, o2y, o2x, o2y);
		s00 = dArm * T.M00 * right;
		s01 = dArm * T.M01 * right;
		s10 = dArm * T.M10 * right;
		s11 = dArm * T.M11 * right;
		T = Outer22(dL2x, dL2y, dR2x, dR2y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		T = Outer22(dR2x, dR2y, dL2x, dL2y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		{
			const FSimd4 dd = e1db * left;
			s00 += dd;
			s11 += dd;
		}
		H[2][2] = w * s00;
		H[2][3] = w * s01;
		H[3][2] = w * s10;
		H[3][3] = w * s11;
		T = Outer22(o2x, o2y, o3x, o3y);
		s00 = dArm * T.M00 * right;
		s01 = dArm * T.M01 * right;
		s10 = dArm * T.M10 * right;
		s11 = dArm * T.M11 * right;
		s01 = VFma(-areaRatio, right, s01);
		s10 = VFma(areaRatio, right, s10);
		T = Outer22(dL2x, dL2y, dR3x, dR3y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		T = Outer22(dR2x, dR2y, dL3x, dL3y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		{
			const FSimd4 dd = (-e01db) * left;
			s00 += dd;
			s11 += dd;
		}
		H[2][4] = w * s00;
		H[2][5] = w * s01;
		H[3][4] = w * s10;
		H[3][5] = w * s11;
		T = Outer22(o3x, o3y, o3x, o3y);
		s00 = dArm * T.M00 * right;
		s01 = dArm * T.M01 * right;
		s10 = dArm * T.M10 * right;
		s11 = dArm * T.M11 * right;
		T = Outer22(dL3x, dL3y, dR3x, dR3y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		T = Outer22(dR3x, dR3y, dL3x, dL3y);
		s00 += T.M00;
		s01 += T.M01;
		s10 += T.M10;
		s11 += T.M11;
		{
			const FSimd4 dd = e0db * left;
			s00 += dd;
			s11 += dd;
		}
		H[4][4] = w * s00;
		H[4][5] = w * s01;
		H[5][4] = w * s10;
		H[5][5] = w * s11;
		H[2][0] = H[0][2];
		H[2][1] = H[1][2];
		H[3][0] = H[0][3];
		H[3][1] = H[1][3];
		H[4][0] = H[0][4];
		H[4][1] = H[1][4];
		H[5][0] = H[0][5];
		H[5][1] = H[1][5];
		H[4][2] = H[2][4];
		H[4][3] = H[3][4];
		H[5][2] = H[2][5];
		H[5][3] = H[3][5];
	}
}
