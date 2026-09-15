// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "VerseField.h"
#include "VerseLocalizableInt.generated.h"

namespace verse
{

UCLASS(MinimalAPI, Verse = (name = "localizable_int", module = "Verse"))
class localizable_int : public localizable_value
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<int64> Value;
};

}
