// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "VerseField.h"
#include "VerseLocalizableFloat.generated.h"

namespace verse
{

UCLASS(MinimalAPI, Verse = (name = "localizable_float", module = "Verse"))
class localizable_float : public localizable_value
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<double> Value;
};

}
