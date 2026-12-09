// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/SimdTriMath.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/Vr9Frame.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	/** Width-4 per-tri JOULE residuals (rA/rB, R9a/R9b) and their 6-column Jacobians; Dimless applies the R normalization */
	static void JouleTriJacT(const FSimd4 Nrm[3], FSimd4 RVal, const FSimd4 gu[3], const FSimd4 gv[3], int32 Dimless,
	                         int32 Extension, const FSimd4 Tu[3], const FSimd4 Tv[3],
	                         FSimd4 rA[3], FSimd4 rB[3], FSimd4 R9a[3], FSimd4 R9b[3], FSimd4 JA[3][6], FSimd4 JB[3][6], FSimd4 JRa[3][6],
	                         FSimd4 JRb[3][6])
	{
		// Extension: the field's gradients are the map's tangential frame, nothing along the normal, no scale term
		if (Extension)
		{
			FSimd4 ScaleR = 1.0;
			if (Dimless)
			{
				ScaleR = 1.0 / VSqrt(RVal);
			}

			for (int32 k = 0; k < 3; ++k)
			{
				rA[k] = (gu[k] - Tu[k]) * ScaleR;
				rB[k] = (gv[k] - Tv[k]) * ScaleR;
				R9a[k] = 0.0;
				R9b[k] = 0.0;
			}

			for (int32 i = 0; i < 3; ++i)
			{
				for (int32 j = 0; j < 6; ++j)
				{
					JA[i][j] = (j == i) ? ScaleR : FSimd4(0.0);
					JB[i][j] = (j == 3 + i) ? ScaleR : FSimd4(0.0);
					JRa[i][j] = 0.0;
					JRb[i][j] = 0.0;
				}
			}

			return;
		}

		FSimd4 ngu[3];
		VCrossT(Nrm, gu, ngu);

		for (int32 k = 0; k < 3; ++k)
		{
			rA[k] = ngu[k] - gv[k];
		}

		FSimd4 gvn[3];
		VCrossT(gv, Nrm, gvn);

		for (int32 k = 0; k < 3; ++k)
		{
			rB[k] = gvn[k] - gu[k];
		}

		FSimd4 Uf[3];
		FSimd4 Vf[3];
		Vr9FrameT(Nrm, gu, gv, RVal, Uf, Vf);

		const auto MaskValid = MaskAnd(VNrmT(gu) > GFrameGradEps, VNrmT(gv) > GFrameGradEps);
		{
			FSimd4 CrossA[3];
			FSimd4 CrossB[3];
			VCrossT(gu, Vf, CrossA);
			VCrossT(Uf, gv, CrossB);
			for (int32 k = 0; k < 3; ++k)
			{
				R9a[k] = VSelect(MaskValid, CrossA[k] - RVal * Nrm[k], 0.0);
				R9b[k] = VSelect(MaskValid, CrossB[k] - RVal * Nrm[k], 0.0);
			}
		}
		
		FSimd4 ScaleR = 1.0;
		FSimd4 ScaleA = 1.0;
		
		if (Dimless)
		{
			ScaleR = 1.0 / VSqrt(RVal);
			ScaleA = 1.0 / RVal;
		}
		
		for (int32 k = 0; k < 3; ++k)
		{
			rA[k] = rA[k] * ScaleR;
			rB[k] = rB[k] * ScaleR;
			R9a[k] = R9a[k] * ScaleA;
			R9b[k] = R9b[k] * ScaleA;
		}
		
		const FSimd4 nx = Nrm[0];
		const FSimd4 ny = Nrm[1];
		const FSimd4 nz = Nrm[2];
		const FSimd4 JA0[3][6] = {{0.0, -nz, ny, -1.0, 0.0, 0.0}, {nz, 0.0, -nx, 0.0, -1.0, 0.0}, {-ny, nx, 0.0, 0.0, 0.0, -1.0}};
		const FSimd4 JB0[3][6] = {{-1.0, 0.0, 0.0, 0.0, nz, -ny}, {0.0, -1.0, 0.0, -nz, 0.0, nx}, {0.0, 0.0, -1.0, ny, -nx, 0.0}};
		const FSimd4 vx = Vf[0];
		const FSimd4 vy = Vf[1];
		const FSimd4 vz = Vf[2];
		const FSimd4 ux = Uf[0];
		const FSimd4 uy = Uf[1];
		const FSimd4 uz = Uf[2];
		const FSimd4 JRa0[3][6] = {{0.0, vz, -vy, 0.0, 0.0, 0.0}, {-vz, 0.0, vx, 0.0, 0.0, 0.0}, {vy, -vx, 0.0, 0.0, 0.0, 0.0}};
		const FSimd4 JRb0[3][6] = {{0.0, 0.0, 0.0, 0.0, -uz, uy}, {0.0, 0.0, 0.0, uz, 0.0, -ux}, {0.0, 0.0, 0.0, -uy, ux, 0.0}};
		
		for (int32 i = 0; i < 3; ++i)
		{
			for (int32 j = 0; j < 6; ++j)
			{
				JA[i][j] = JA0[i][j];
				JB[i][j] = JB0[i][j];
				JRa[i][j] = VSelect(MaskValid, JRa0[i][j], 0.0);
				JRb[i][j] = VSelect(MaskValid, JRb0[i][j], 0.0);
			}
		}
		
		if (Dimless)
		{
			for (int32 i = 0; i < 3; ++i)
			{
				for (int32 j = 0; j < 6; ++j)
				{
					JA[i][j] = JA[i][j] * ScaleR;
					JB[i][j] = JB[i][j] * ScaleR;
					JRa[i][j] = JRa[i][j] * ScaleA;
					JRb[i][j] = JRb[i][j] * ScaleA;
				}
			}
		}
	}
}
