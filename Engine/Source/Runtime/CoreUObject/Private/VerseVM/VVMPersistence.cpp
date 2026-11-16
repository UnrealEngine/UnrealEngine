// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMPersistence.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace Verse
{

TOptional<TMap<FJsonObject::FStringType, TSharedPtr<FJsonValue>>> MapFromPersistentJson(const FJsonObject& JsonObject)
{
	TMap<FJsonObject::FStringType, TSharedPtr<FJsonValue>> JsonValues;
	for (auto&& [FieldKey, FieldJsonValue] : JsonObject.Values)
	{
		// Ignore dummy padding field, package name field, and class name field.
		int32 Index;
		const FStringView FieldKeyView(FieldKey);
		if (FieldKeyView.FindChar('$', Index))
		{
			continue;
		}
		TOptional<FStringView> ShortName = NameToShortName(FieldKeyView);
		if (!ShortName)
		{
			return {};
		}
		JsonValues.Emplace(FString(*ShortName), FieldJsonValue);
	}
	return JsonValues;
}

TSharedPtr<FJsonObject> MigrateVector3AsPositionJson(const FJsonObject& JsonObject)
{
	TOptional<TMap<FJsonObject::FStringType, TSharedPtr<FJsonValue>>> JsonValues = MapFromPersistentJson(JsonObject);
	if (!JsonValues)
	{
		return nullptr;
	}
	// Reads the number in the field `FieldName` of `InJsonValues`. Fails if there is no such field or it is not a number.
	auto FindNumber = [](const TMap<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& InJsonValues, const TCHAR* FieldName, double& OutValue)
	{
		const TSharedPtr<FJsonValue>* JsonValue = InJsonValues.Find(FieldName);
		return JsonValue && (*JsonValue)->TryGetNumber(OutValue);
	};

	double Forward, Left, Up;
	if (!FindNumber(*JsonValues, TEXT("X"), Forward) || !FindNumber(*JsonValues, TEXT("Y"), Left) || !FindNumber(*JsonValues, TEXT("Z"), Up))
	{
		return nullptr;
	}
	if (Left != 0.0)
	{
		Left = -Left;
	}

	TSharedRef<FJsonObject> Migrated = MakeShared<FJsonObject>();
	Migrated->SetField(ShortNameToFieldName(TEXT("Forward")), MakeShared<FJsonValueNumber>(Forward));
	Migrated->SetField(ShortNameToFieldName(TEXT("Left")), MakeShared<FJsonValueNumber>(Left));
	Migrated->SetField(ShortNameToFieldName(TEXT("Up")), MakeShared<FJsonValueNumber>(Up));
	return Migrated;
}

} // namespace Verse
