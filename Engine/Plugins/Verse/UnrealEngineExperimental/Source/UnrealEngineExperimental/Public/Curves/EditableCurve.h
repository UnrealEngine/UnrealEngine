// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Temporary.Curves.editable_curve.gen.h"
#include "Curves/CurveFloat.h"

#define UE_API UNREALENGINEEXPERIMENTAL_API


namespace verse {

class editable_curve : public UCurveFloat
{
	EDITABLE_CURVE_BODY()

public:

	// Verse API
	UE_API double Evaluate(double Time);
};

}

#undef UE_API
