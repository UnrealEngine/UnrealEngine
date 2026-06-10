// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Verse.Easing.cubic_bezier_capture_internal.gen.h"

namespace verse
{

class cubic_bezier_capture_internal : public UObject
{
	CUBIC_BEZIER_CAPTURE_INTERNAL_DEF()

public:
	TVal<double> X1;
	TVal<double> Y1;
	TVal<double> X2;
	TVal<double> Y2;
};

}