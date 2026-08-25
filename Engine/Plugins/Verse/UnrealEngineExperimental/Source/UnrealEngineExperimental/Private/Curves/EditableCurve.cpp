// Copyright Epic Games, Inc. All Rights Reserved.

#include "Curves/EditableCurve.h"

#include "Verse.Verse.gen.h"
#include "Temporary.Curves.editable_curve.gen.ipp"
#include "Temporary.Curves.curve_float_base.gen.ipp"

namespace verse {

double editable_curve::Evaluate(double Time)
{
	return GetFloatValue(Time);
}

}
