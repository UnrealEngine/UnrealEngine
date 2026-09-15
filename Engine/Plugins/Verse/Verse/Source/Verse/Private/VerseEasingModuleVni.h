// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VerseEasingModuleVni.generated.h"

namespace verse
{
VMODULE(Verse = (name = "Easing", module = "Verse"))
class Verse_Verse_org_Verse_Easing_module_impl : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable))
	static double CubicBezierInterpInternal(double Value, double X1, double Y1, double X2, double Y2);

	UFUNCTION(Verse = (verse_callable))
	static TVerseFunction<double(double)> CubicBezier(double X1, double Y1, double X2, double Y2);

	UFUNCTION(Verse = (native_callable))
	static double Linear(double Value);

	UFUNCTION(Verse = (native_callable))
	static double Ease(double Value);

	UFUNCTION(Verse = (native_callable))
	static double EaseIn(double Value);

	UFUNCTION(Verse = (native_callable))
	static double EaseOut(double Value);

	UFUNCTION(Verse = (native_callable))
	static double EaseInOut(double Value);
};

} // namespace verse
