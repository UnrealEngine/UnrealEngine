// Copyright Epic Games, Inc. All Rights Reserved.

#include "Routers/GlobalConfigurationConsoleCommandRouter.h"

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
		TEXT("Register a new value into the Global Configuration Data system that will override all others"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RegisterValueCommandHandler));

	FAutoConsoleCommand UnregisterValueCommand(
		TEXT("GCD.UnregisterValue"),
		TEXT("Remove a value from the Global Configuration Data system that was overriding all others"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&UnregisterValueCommandHandler));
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

	GlobalConfigurationConfigRouter_Private::StoredData.Emplace(EntryName, ParsedValue.ToSharedRef());
	UE_LOGFMT(LogGlobalConfigurationData, Verbose, "Registering Console Command value for {EntryName}: {EntryValue}", EntryName, Value);
	return true;
}

void FGlobalConfigurationConsoleCommandRouter::UnregisterValue(const FString& EntryName)
{
	GlobalConfigurationConfigRouter_Private::StoredData.Remove(EntryName);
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
