// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Showable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "showable", module = "Verse"))
class Ushowable : public UInterface
{
	GENERATED_BODY()
};

class Ishowable : public IInterface
{
	GENERATED_BODY()
};
} // namespace verse
