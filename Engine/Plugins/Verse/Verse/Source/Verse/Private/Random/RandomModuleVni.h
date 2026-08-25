// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RandomModuleVni.generated.h"

namespace verse
{
VMODULE(Verse = (name = "Random"))
class Verse_Verse_org_Random_module_impl : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable))
	static double GetRandomFloat(double Low, double High);

	UFUNCTION(Verse = (verse_callable))
	static int64 GetRandomInt(int64 Low, int64 High);
};

} // namespace verse
