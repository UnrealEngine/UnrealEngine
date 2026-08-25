// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subscribable.h"
#include "Listenable.generated.h"

namespace verse
{

UINTERFACE(Verse = (name = "listenable", module = "Verse"))
class Ulistenable : public UInterface VINTERFACES(verse::Isubscribable)
{
	GENERATED_BODY()
};

class Ilistenable : public IInterface
{
	GENERATED_BODY()
};

}