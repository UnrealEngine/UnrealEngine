// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Curves/EditableCurve.h"

#include "Verse.h"
#include "Temporary.Curves.editable_curve.gen.ipp"
#include "Temporary.Curves.curve_float_base.gen.ipp"

namespace verse {

double editable_curve::Evaluate(double Time)
{
	return GetFloatValue(Time);
}

}
