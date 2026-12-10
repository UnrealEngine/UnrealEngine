// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"

namespace UE::Audio::WidgetToolkit
{
	// Number formatting helpers for displayed values.
	namespace ValueFormatUtils
	{
		// Decimal places needed to render InValue exactly, capped at 3.
		inline int32 CountDecimals(float InValue)
		{
			int32 Decimals = 0;
			float Scaled = InValue;

			// The relative tolerance absorbs float scaling error (a few 1e-7) but must stay well below 0.5
			// relative, or real fractions at larger magnitudes (e.g. 500.25) read as whole numbers.
			while (Decimals < 3 && !FMath::IsNearlyEqual(Scaled, FMath::RoundToFloat(Scaled), FMath::Abs(Scaled) * 1.0e-6f))
			{
				Scaled *= 10.0f;
				++Decimals;
			}

			return Decimals;
		}
	}
}
