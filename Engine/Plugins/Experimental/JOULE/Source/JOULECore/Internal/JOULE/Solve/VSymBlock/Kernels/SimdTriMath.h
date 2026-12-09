// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"

namespace JOULE
{
	static FORCEINLINE FSimd4 VDotT(const FSimd4 a[3], const FSimd4 b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

	static FORCEINLINE void VCrossT(const FSimd4 a[3], const FSimd4 b[3], FSimd4 o[3])
	{
		o[0] = a[1] * b[2] - a[2] * b[1];
		o[1] = a[2] * b[0] - a[0] * b[2];
		o[2] = a[0] * b[1] - a[1] * b[0];
	}

	static FORCEINLINE FSimd4 VNrmT(const FSimd4 a[3]) { return VSqrt(VDotT(a, a)); }
}
