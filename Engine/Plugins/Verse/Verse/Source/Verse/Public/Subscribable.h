// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Subscribable.generated.h"

namespace verse
{
class cancelable;

UINTERFACE(Verse = (name = "subscribable", module = "Verse"))
class Usubscribable : public UInterface
{
	GENERATED_BODY()
};

class Isubscribable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, name = "Subscribe(:t->void)"))
	virtual TInterfaceInstance<verse::cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback) = 0;
};
} // namespace verse
