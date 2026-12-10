// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JsonVersePath.h"

#include "Dom/JsonObject.h"
#include "Verse/VersePathLibrary.h"

namespace UE::Json::Private
{
	bool IsVersePathStruct(const UScriptStruct* InStruct)
	{
		return InStruct && InStruct == TBaseStructure<UE::Core::FVersePath>::Get();
	}

	void MakeVersePathSchema(const TSharedRef<FJsonObject>& OutSchema)
	{
		OutSchema->SetStringField(TEXT("type"), TEXT("string"));
		// The grammar documented on the reflected FVersePath in NoExportTypes.h. No "description": the pattern states
		// the grammar machine-readably, and this schema sits in a property's slot, where prose would shadow what that
		// property documents about itself.
		OutSchema->SetStringField(TEXT("pattern"),
			TEXT("^$|^/[A-Za-z0-9_][A-Za-z0-9_.-]*(@[A-Za-z0-9_][A-Za-z0-9_.-]*)?(/[A-Za-z_][A-Za-z0-9_]*)*$"));
	}
}
