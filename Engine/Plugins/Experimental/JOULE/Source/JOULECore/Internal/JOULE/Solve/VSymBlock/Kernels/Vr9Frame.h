// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/SimdTriMath.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	static constexpr double GFrameProjEps  = 1e-12;
	static constexpr double GFrameOrthoEps = 1e-9;
	static constexpr double GFrameGradEps  = 1e-6;

	static void Vr9FrameT(const FSimd4 Nrm[3], const FSimd4 gu[3], const FSimd4 gv[3], FSimd4 RVal, FSimd4 Uf[3], FSimd4 Vf[3])
	{
		const FSimd4 dun = VDotT(gu, Nrm);
		const FSimd4 dvn = VDotT(gv, Nrm);
		const FSimd4 pu[3] = {gu[0] - Nrm[0] * dun, gu[1] - Nrm[1] * dun, gu[2] - Nrm[2] * dun};
		const FSimd4 pv[3] = {gv[0] - Nrm[0] * dvn, gv[1] - Nrm[1] * dvn, gv[2] - Nrm[2] * dvn};
		const FSimd4 PuNorm = VNrmT(pu);
		const auto MaskPu = PuNorm > GFrameProjEps;
		
		FSimd4 T1[3];
		for (int32 k = 0; k < 3; ++k)
		{
			T1[k] = VSelect(MaskPu, pu[k] / PuNorm, pu[k]);
		}
		
		const FSimd4 pvT1 = VDotT(pv, T1);
		const FSimd4 t2[3] = {pv[0] - T1[0] * pvT1, pv[1] - T1[1] * pvT1, pv[2] - T1[2] * pvT1};
		const FSimd4 T2Norm = VNrmT(t2);
		FSimd4 cr0[3];
		VCrossT(Nrm, T1, cr0);
		
		const auto MaskT2 = T2Norm > GFrameOrthoEps;
		
		FSimd4 T2[3];
		for (int32 k = 0; k < 3; ++k)
		{
			T2[k] = VSelect(MaskT2, t2[k] / T2Norm, cr0[k]);
		}
		
		const FSimd4 ScaleT = VSqrt(VSelect(RVal > 0.0, RVal, 0.0));
		for (int32 k = 0; k < 3; ++k)
		{
			Uf[k] = ScaleT * T1[k];
			Vf[k] = ScaleT * T2[k];
		}
		
		FSimd4 cr[3];
		VCrossT(Uf, Vf, cr);
		const auto MaskFlip = VDotT(cr, Nrm) < 0.0;
		for (int32 k = 0; k < 3; ++k)
		{
			Vf[k] = VSelect(MaskFlip, -Vf[k], Vf[k]);
		}
	}
}
