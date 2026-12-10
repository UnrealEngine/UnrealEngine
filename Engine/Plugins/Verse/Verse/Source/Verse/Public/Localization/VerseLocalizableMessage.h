// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "Localization/VerseMessage.h"
#include "VerseField.h"
#include "VerseLocalizableMessage.generated.h"

namespace verse
{

UCLASS(MinimalAPI, Verse = (name = "localizable_message", module = "Verse"))
class localizable_message : public localizable_value
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TVal<TNonNullPtr<verse::message>> Value{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

}
