// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Enableable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "enableable", module = "Verse"))
class Uenableable : public UInterface
{
	GENERATED_BODY()
};

class Ienableable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Enable() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Disable() = 0;

	UFUNCTION(Verse = (verse_callable, decides))
	virtual TOptional<EVerseTrue> IsEnabled() = 0;
};
} // namespace verse
