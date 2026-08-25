// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseJSONModuleVNI.h"
#include "JSON/VerseJSON.h"

namespace verse
{
TOptional<TNonNullPtr<verse::value>> VerseJSON_UnrealEngine_com_JSON_module_impl::Parse(verse::string const& JSONString)
{
	return verse::JSON::Parse(JSONString);
}
}
