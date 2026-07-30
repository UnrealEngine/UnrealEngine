// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_BPVM

#include "UObject/Interface.h"
#include "VerseAwaitable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "awaitable", module = "Concurrency", noalias))
class Uawaitable : public UInterface
{
	GENERATED_BODY()
};

class Iawaitable : public IInterface
{
	GENERATED_BODY()
};
}

#endif // WITH_VERSE_BPVM
