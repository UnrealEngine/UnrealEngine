// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Routers/GlobalConfigurationConsoleCommandRouter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GlobalConfigurationDataInternal.h"
#include "HAL/IConsoleManager.h"

#if !UE_BUILD_SHIPPING
namespace GlobalConfigurationConfigRouter_Private
{
	TMap<FString, TSharedRef<FJsonValue>> StoredData;

	void RegisterValueCommandHandler(const TArray<FString>& Args)
	{
		if (Args.Num() == 2)
		{
			if (!FGlobalConfigurationConsoleCommandRouter::RegisterValue(Args[0], Args[1]))
			{
				UE_LOGFMT(LogGlobalConfigurationData, Error, "GCD.RegisterValue failed to parse value for {EntryName}: {EntryValue}", Args[0], Args[1]);
			}
		}
		else
		{
			UE_LOGFMT(LogGlobalConfigurationData, Verbose, "GCD.RegisterValue called with an incorrect number of arguments, did you forget quotes on the value?");
		}
	}

	void UnregisterValueCommandHandler(const TArray<FString>& Args)
	{
		if (!Args.IsEmpty())
		{
			FGlobalConfigurationConsoleCommandRouter::UnregisterValue(Args[0]);
		}
	}

	FAutoConsoleCommand RegisterValueCommand(
		TEXT("GCD.RegisterValue"),
		TEXT("Register a new value into the Global Configuration Data system that will override all others. Value may be either a field or an object"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RegisterValueCommandHandler));

	FAutoConsoleCommand UnregisterValueCommand(
		TEXT("GCD.UnregisterValue"),
		TEXT("Remove a value from the Global Configuration Data system that was overriding all others. Value may be either a field or an object"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&UnregisterValueCommandHandler));

	TSharedPtr<FJsonObject> ResolveEntryObject(const FString& EntryName, bool bCreateIfMissing)
	{
		TSharedPtr<FJsonObject> StoredObject;
		if (TSharedRef<FJsonValue>* StoredValue = StoredData.Find(EntryName))
		{
			if ((*StoredValue)->Type == EJson::Object)
			{
				StoredObject = (*StoredValue)->AsObject();
			}
		}

		if (StoredObject.IsValid())
		{
			return StoredObject;
		}

		if (bCreateIfMissing)
		{
			UE_LOGFMT(LogGlobalConfigurationData, Verbose, "Registering new Console Command object {EntryName}", EntryName);

			StoredObject = MakeShared<FJsonObject>();
			StoredData.Emplace(EntryName, MakeShared<FJsonValueObject>(StoredObject));
		}

		return StoredObject;
	}
}

FGlobalConfigurationConsoleCommandRouter::FGlobalConfigurationConsoleCommandRouter()
: IGlobalConfigurationRouter(TEXT("ConsoleCommand"), INT32_MAX)
{
}

bool FGlobalConfigurationConsoleCommandRouter::RegisterValue(const FString& EntryName, const FStringView& Value)
{
	if (Value.IsEmpty())
	{
		return false;
	}

	TSharedPtr<FJsonValue> ParsedValue = TryParseString(Value);
	if (!ensure(ParsedValue.IsValid()))
	{
		return false;
	}

	FString ObjectName;
	FString FieldName;
	if (EntryName.Split(TEXT("."), &ObjectName, &FieldName) && !ObjectName.IsEmpty() && !FieldName.IsEmpty())
	{
		TSharedPtr<FJsonObject> StoredObject = GlobalConfigurationConfigRouter_Private::ResolveEntryObject(ObjectName, /*bCreateIfMissing*/ true);
		StoredObject->SetField(FieldName, ParsedValue);
		UE_LOGFMT(LogGlobalConfigurationData, Verbose, "Registering Console Command value for object {ObjectName} field {FieldName}: {EntryValue}", ObjectName, FieldName, Value);
	}
	else
	{
		GlobalConfigurationConfigRouter_Private::StoredData.Emplace(EntryName, ParsedValue.ToSharedRef());
		UE_LOGFMT(LogGlobalConfigurationData, Verbose, "Registering Console Command value for {EntryName}: {EntryValue}", EntryName, Value);
	}

	return true;
}

void FGlobalConfigurationConsoleCommandRouter::UnregisterValue(const FString& EntryName)
{
	FString ObjectName;
	FString FieldName;
	if (EntryName.Split(TEXT("."), &ObjectName, &FieldName) && !ObjectName.IsEmpty() && !FieldName.IsEmpty())
	{
		if (TSharedPtr<FJsonObject> StoredObject = GlobalConfigurationConfigRouter_Private::ResolveEntryObject(ObjectName, /*bCreateIfMissing*/ false))
		{
			StoredObject->RemoveField(FieldName);
			if (StoredObject->Values.IsEmpty())
			{
				GlobalConfigurationConfigRouter_Private::StoredData.Remove(ObjectName);
			}
		}
	}
	else
	{
		GlobalConfigurationConfigRouter_Private::StoredData.Remove(EntryName);
	}
}

TSharedPtr<FJsonValue> FGlobalConfigurationConsoleCommandRouter::TryGetDataFromRouter(const FString& EntryName) const
{
	if (const TSharedRef<FJsonValue>* Value = GlobalConfigurationConfigRouter_Private::StoredData.Find(EntryName))
	{
		return *Value;
	}
	return {};
}

void FGlobalConfigurationConsoleCommandRouter::GetAllDataFromRouter(TMap<FString, TSharedRef<FJsonValue>>& DataOut) const
{
	DataOut = GlobalConfigurationConfigRouter_Private::StoredData;
}
#endif // !UE_BUILD_SHIPPING
