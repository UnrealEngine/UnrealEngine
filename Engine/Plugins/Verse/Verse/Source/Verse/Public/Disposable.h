// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Disposable.generated.h"

namespace verse
{
UINTERFACE(Verse = (name = "disposable", module = "Verse"))
class Udisposable : public UInterface
{
	GENERATED_BODY()
};

class Idisposable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Dispose() = 0;
};
} // namespace verse
