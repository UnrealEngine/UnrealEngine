// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "VerseString.h"
#include "VerseField.h"
#include "VerseLocalizableString.generated.h"

namespace verse
{
UCLASS(MinimalAPI, Verse = (name = "localizable_string", module = "Verse"))
class localizable_string : public localizable_value
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<verse::string> Value;
};

}
