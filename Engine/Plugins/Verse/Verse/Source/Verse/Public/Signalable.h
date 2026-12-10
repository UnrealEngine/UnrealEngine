// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Signalable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "signalable", module = "Verse"))
class Usignalable : public UInterface
{
	GENERATED_BODY()
};

class Isignalable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (native_callable, name = "Signal(:payload)")) // name is needed 
	virtual void Signal(FVerseValue const& Val) = 0;
};
} // namespace verse
