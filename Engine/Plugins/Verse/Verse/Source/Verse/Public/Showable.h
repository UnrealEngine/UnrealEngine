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

private:
	UPROPERTY()
	UE_VERSE_FIELD(bool, __VerseOnly_Show, {});
};

class Ishowable : public IInterface
{
	GENERATED_BODY()
};
} // namespace verse
