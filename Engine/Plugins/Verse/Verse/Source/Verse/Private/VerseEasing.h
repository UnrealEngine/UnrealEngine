// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseEasing.generated.h"

namespace verse
{

UCLASS(MinimalAPI, Verse = (name = "cubic_bezier_capture_internal", module = "Verse/Easing"))
class cubic_bezier_capture_internal : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<double> X1;

	UPROPERTY()
	TVal<double> Y1;

	UPROPERTY()
	TVal<double> X2;

	UPROPERTY()
	TVal<double> Y2;

	UFUNCTION(Verse = (native_callable))
	double Evaluate(double Value);
};

}