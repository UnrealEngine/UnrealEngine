// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Cancelable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "cancelable", module = "Verse"))
class Ucancelable : public UInterface
{
	GENERATED_BODY()
};

class Icancelable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (native_callable))
	virtual void Cancel() = 0;
};
} // namespace verse

