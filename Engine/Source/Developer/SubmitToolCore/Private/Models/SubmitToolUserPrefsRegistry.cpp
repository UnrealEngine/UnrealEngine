// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Models/SubmitToolUserPrefsRegistry.h"

#include "UObject/Class.h"
#include "UObject/UnrealType.h"

FSubmitToolUserPrefInfo::FSubmitToolUserPrefInfo(UScriptStruct* (*InGetStruct)(), const TCHAR* InPropertyName, const TCHAR* InCategory, const TCHAR* InDescription)
	: GetStruct(InGetStruct)
	, PropertyName(InPropertyName)
	, Category(InCategory)
	, Description(InDescription)
{
	FSubmitToolUserPrefsRegistry::RegisterInfo(this);
}

void FSubmitToolUserPrefsRegistry::RegisterStruct(const UScriptStruct* InStruct, TFunction<void*()> InGetInstance, TFunction<void()> InSave)
{
	TArray<FStructEntry>& Structs = GetMutableStructs();
	if (FStructEntry* Existing = Structs.FindByPredicate([InStruct](const FStructEntry& Entry) { return Entry.Struct == InStruct; }))
	{
		Existing->GetInstance = MoveTemp(InGetInstance);
		Existing->Save = MoveTemp(InSave);
	}
	else
	{
		Structs.Add({ InStruct, MoveTemp(InGetInstance), MoveTemp(InSave) });
	}
}

const TArray<FSubmitToolUserPrefsRegistry::FStructEntry>& FSubmitToolUserPrefsRegistry::GetStructs()
{
	return GetMutableStructs();
}

void FSubmitToolUserPrefsRegistry::SaveAll()
{
	for (const FStructEntry& Entry : GetMutableStructs())
	{
		Entry.Save();
	}
}

void FSubmitToolUserPrefsRegistry::RegisterInfo(const FSubmitToolUserPrefInfo* InInfo)
{
	GetInfos().Add(InInfo);
}

const FSubmitToolUserPrefInfo* FSubmitToolUserPrefsRegistry::FindInfo(const UScriptStruct* InStruct, const FProperty* InProperty)
{
	const FString PropertyName = InProperty->GetName();
	for (const FSubmitToolUserPrefInfo* Info : GetInfos())
	{
		if (Info->GetStruct() == InStruct && PropertyName.Equals(Info->PropertyName, ESearchCase::CaseSensitive))
		{
			return Info;
		}
	}

	return nullptr;
}

TArray<FSubmitToolUserPrefsRegistry::FStructEntry>& FSubmitToolUserPrefsRegistry::GetMutableStructs()
{
	static TArray<FStructEntry> Structs;
	return Structs;
}

TArray<const FSubmitToolUserPrefInfo*>& FSubmitToolUserPrefsRegistry::GetInfos()
{
	// Function-local so it is constructed on first use by the FSubmitToolUserPrefInfo statics.
	static TArray<const FSubmitToolUserPrefInfo*> Infos;
	return Infos;
}
