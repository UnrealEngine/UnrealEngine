// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "VerseVM/VVMNativeFunction.h"

#define UE_API VERSE_API

namespace verse::Easing
{
// VerseEasing.cpp
UE_API double CubicBezierInterpInternal(const double InValue, const double InX0, const double InY0, const double InX1, const double InY1);
UE_API TVerseFunction<double(double)> CubicBezier(double X1, double Y1, double X2, double Y2);
}

#undef UE_API
