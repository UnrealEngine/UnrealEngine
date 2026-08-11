// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "VersePropertyChangedInterface.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "property_changed_interface", module = "Native"))
class Uproperty_changed_interface : public UInterface
{
	GENERATED_BODY()
};

class Iproperty_changed_interface : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable))
	virtual void OnPropertyChangedFromVerse(verse::string const& PropertyName) = 0;
};
} // namespace verse