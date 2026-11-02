// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat edition (MCP-1). UE6 reflects UE::Core::FVersePath as a struct (59609234, Verse/VersePathLibrary.h);
// UE 5.9 does not, so no property is a Verse path one (WITH_VERSE_PATH_JSON 0). The schema text is UE6's.

#include "JsonVersePath.h"

#include "Dom/JsonObject.h"

namespace UE::Json::Private
{
	bool IsVersePathStruct(const UScriptStruct* InStruct)
	{
		return false;
	}

	void MakeVersePathSchema(const TSharedRef<FJsonObject>& OutSchema)
	{
		OutSchema->SetStringField(TEXT("type"), TEXT("string"));
		OutSchema->SetStringField(TEXT("pattern"),
			TEXT("^$|^/[A-Za-z0-9_][A-Za-z0-9_.-]*(@[A-Za-z0-9_][A-Za-z0-9_.-]*)?(/[A-Za-z_][A-Za-z0-9_]*)*$"));
	}
}
