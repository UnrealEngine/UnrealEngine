// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "VerseValue.h"
#include "VerseString.h"
#include "VerseJSONModuleVNI.generated.h"

namespace verse
{
VMODULE(Verse = (is_root, name = "JSON"))
class VerseJSON_UnrealEngine_com_JSON_module_impl : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, decides))
	static TOptional<TNonNullPtr<verse::value>> Parse(verse::string const& JSONString);
};
}