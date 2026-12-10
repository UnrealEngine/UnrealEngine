// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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