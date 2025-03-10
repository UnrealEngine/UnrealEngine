// Copyright Epic Games, Inc. All Rights Reserved.

#include "TakeRecorderNamingTokensWidgetData.h"

TArray<FString>& UTakeRecorderNamingTokensWidgetData::FindOrAddTokenKeysForField(const FString& InFieldName)
{
	if (FTakeRecorderNamingTokensFieldMapping* Match = FieldToUndefinedKeys.FindByPredicate([&InFieldName](const FTakeRecorderNamingTokensFieldMapping& Fields)
	{
		return Fields.FieldName == InFieldName;
	}))
	{
		return Match->UndefinedKeys;
	}
	FTakeRecorderNamingTokensFieldMapping Data;
	Data.FieldName = InFieldName;
	return FieldToUndefinedKeys.Add_GetRef(Data).UndefinedKeys;
}

bool UTakeRecorderNamingTokensWidgetData::IsTokenKeyUndefined(const FString& InTokenKey) const
{
	for (const FTakeRecorderNamingTokensFieldMapping& TokenFieldMapping : FieldToUndefinedKeys)
	{
		if (TokenFieldMapping.UndefinedKeys.Contains(InTokenKey))
		{
			return true;
		}
	}

	return false;
}
