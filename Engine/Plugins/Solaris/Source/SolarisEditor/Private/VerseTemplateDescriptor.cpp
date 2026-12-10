// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTemplateDescriptor.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonReader.h"
#include "Misc/FileHelper.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTemplateDescriptor)

bool FVerseTemplateDescriptor::ReadFromFile(const TCHAR* FileName)
{
	FString JsonString;
	if (FFileHelper::LoadFileToString(JsonString, FileName))
	{
		return Read(JsonString);
	}
	return false;
}

bool FVerseTemplateDescriptor::Read(const FString& JsonString)
{
	TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JsonString);
	TSharedPtr<FJsonObject> JsonObject;
	if (FJsonSerializer::Deserialize(JsonReader, JsonObject) && JsonObject.IsValid())
	{
		return Read(JsonObject.ToSharedRef());
	}
	return false;
}

bool FVerseTemplateDescriptor::Read(const TSharedRef<FJsonObject>& JsonObject)
{
	if (FJsonObjectConverter::JsonObjectToUStruct(JsonObject, this))
	{
		if (Replacements.Num())
		{
			// Sanitize invalid replacement entries
			TArray<FVerseTemplateReplacement> SanitizedReplacements;
			SanitizedReplacements.Reserve(Replacements.Num());
			for (FVerseTemplateReplacement& Replacement : Replacements)
			{
				if (!Replacement.Token.IsEmpty())
				{
					if (Replacement.Title.IsEmpty())
					{
						Replacement.Title = Replacement.Token;
					}
					SanitizedReplacements.Add(MoveTemp(Replacement));
				}
			}
			Replacements = MoveTemp(SanitizedReplacements);
		}
		return true;
	}
	return false;
}

