// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConsoleToolset.h"

#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/DefaultValueHelper.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConsoleToolset)

FString UConsoleToolset::SearchCVars(const FString& Name)
{
	TSharedPtr<FJsonObject> Results = MakeShared<FJsonObject>();
	const auto OnConsoleVariable = [&Results](const TCHAR* Name, IConsoleObject* CVar)
	{
		if (TSharedPtr<FJsonObject> CVarJson = CVarToJson(CVar->AsVariable()))
		{
			Results->SetObjectField(Name, CVarJson);
		}
	};
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	ConsoleManager.ForEachConsoleObjectThatContains(FConsoleObjectVisitor::CreateLambda(OnConsoleVariable), *Name);
	FString JsonString;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> JsonWriter =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&JsonString);
	FJsonSerializer::Serialize(Results.ToSharedRef(), JsonWriter);
	return JsonString;
}

FString UConsoleToolset::GetCVarValue(const FString& Name)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Name);
	if (!CVar || !CVar->IsEnabled())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Console variable not found: %s"), *Name));
		return FString();
	}
	return CVar->GetString();
}

void UConsoleToolset::SetCVarValue(const FString& Name, const FString& Value)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Name);
	if (!CVar || !CVar->IsEnabled())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Console variable not found: %s"), *Name));
		return;
	}
	if ((CVar->GetFlags() & ECVF_ReadOnly) != 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Console variable is read-only: %s"), *Name));
		return;
	}

	// Type-check the input against the cvar's declared type before letting Set()
	// silently coerce (e.g. "abc" -> 0 on an int).
	const TCHAR* ExpectedType = nullptr;
	if (CVar->IsVariableBool())
	{
		bool Parsed; if (!FDefaultValueHelper::ParseBool(Value, Parsed)) ExpectedType = TEXT("bool");
	}
	else if (CVar->IsVariableInt())
	{
		int32 Parsed; if (!FDefaultValueHelper::ParseInt(Value, Parsed)) ExpectedType = TEXT("int");
	}
	else if (CVar->IsVariableFloat())
	{
		float Parsed; if (!FDefaultValueHelper::ParseFloat(Value, Parsed)) ExpectedType = TEXT("float");
	}
	else
	{
		// string / other: accept any input.
	}

	if (ExpectedType)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Expected %s value for %s, got '%s'."), ExpectedType, *Name, *Value));
		return;
	}

	CVar->Set(*Value, ECVF_SetByConsole);
}

TSharedPtr<FJsonObject> UConsoleToolset::CVarToJson(IConsoleObject* CVar)
{
	if (!CVar || !CVar->IsEnabled())
	{
		return nullptr;
	}

	TSharedPtr<FJsonObject> CVarData = MakeShared<FJsonObject>();
	CVarData->SetStringField(FString(TEXT("help")), CVar->GetHelp());
	if (IConsoleVariable* Variable = CVar->AsVariable())
	{
		if (Variable->IsVariableBool())
		{
			CVarData->SetBoolField(
				FString(TEXT("value")), Variable->GetBool());
		}
		else if (Variable->IsVariableInt())
		{
			CVarData->SetNumberField(
				FString(TEXT("value")), Variable->GetInt());
		}
		else if (Variable->IsVariableFloat())
		{
			CVarData->SetNumberField(
				FString(TEXT("value")), Variable->GetFloat());
		}
		else if (Variable->IsVariableString())
		{
			CVarData->SetStringField(
				FString(TEXT("value")), Variable->GetString());
		}
		else
		{
			CVarData->SetStringField(TEXT("value"), Variable->GetDefaultValue());
		}
	}
	return CVarData;
}
