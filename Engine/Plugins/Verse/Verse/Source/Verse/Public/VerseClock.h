// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/Interface.h"
#include "VerseClock.generated.h"

namespace verse
{


UINTERFACE(Verse = (name = "clock", module = "Verse"))
class Uclock : public UInterface
{
	GENERATED_BODY()
};

class Iclock : public IInterface
{
	GENERATED_BODY()

public:

	UFUNCTION(Verse = (verse_callable, read_only))
	virtual double GetSeconds() = 0;

};


} // namespace verse


