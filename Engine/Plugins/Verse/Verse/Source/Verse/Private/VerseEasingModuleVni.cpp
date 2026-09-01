// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseEasingModuleVni.h"
#include "Easing.h"

namespace verse
{
double Verse_Verse_org_Verse_Easing_module_impl::CubicBezierInterpInternal(double Value, double X1, double Y1, double X2, double Y2)
{
	return verse::Easing::CubicBezierInterpInternal(Value, X1, Y1, X2, Y2);
}

TVerseFunction<double(double)> Verse_Verse_org_Verse_Easing_module_impl::CubicBezier(double X1, double Y1, double X2, double Y2)
{
	return verse::Easing::CubicBezier(X1, Y1, X2, Y2);
}
}
