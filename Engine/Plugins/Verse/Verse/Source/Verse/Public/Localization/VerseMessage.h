// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Templates/NonNullPointer.h"
#include "VerseString.h"
#include "VerseMessage.generated.h"

namespace verse
{
class localizable_value;

USTRUCT(Verse = (name = "locale", module = "Verse"))
struct locale
{
	GENERATED_BODY()
};

UCLASS(MinimalAPI, Verse = (name = "message", module = "Verse"))
class message : public UObject
{
	GENERATED_BODY()

public:
	VERSE_API message();

	UPROPERTY()
	TVal<verse::string> Key;

	UPROPERTY()
	TVal<verse::string> DefaultText;

	UPROPERTY()
	TVal<TMap<verse::string, TNonNullPtr<verse::localizable_value>>> Substitutions;

	virtual bool IsSupportedForNetworking() const override { return true; }
};
}
