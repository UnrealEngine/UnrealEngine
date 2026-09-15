// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Disposable.h"
#include "Invalidatable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "invalidatable", module = "Verse"))
class Uinvalidatable : public UInterface VINTERFACES(verse::Idisposable)
{
	GENERATED_BODY()
};

class Iinvalidatable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, decides))
	virtual TOptional<EVerseTrue> IsValid() = 0;
};
} // namespace verse
