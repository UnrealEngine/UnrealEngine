// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "DataConsoleVariableAsset.h"
#include "DataConsoleVariableDefinition.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace DataDrivenConsoleVariables::Tests
{
	// Prefix for every console variable these tests register, so a leaked variable is obvious in the console and
	// cannot collide with a real one.
	inline const TCHAR* VariablePrefix = TEXT("DDCVarTest.");

	inline FString MakeVariableName(const FString& Suffix)
	{
		return FString(VariablePrefix) + Suffix;
	}

	inline FDataConsoleVariableDefinition MakeBoolDefinition(const FString& Name, bool bDefaultValue)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = Name;
		Definition.Type = EDataConsoleVariableType::Bool;
		Definition.bDefaultValue = bDefaultValue;
		return Definition;
	}

	inline FDataConsoleVariableDefinition MakeIntDefinition(const FString& Name, int32 DefaultValue)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = Name;
		Definition.Type = EDataConsoleVariableType::Int;
		Definition.DefaultValueInt = DefaultValue;
		return Definition;
	}

	inline FDataConsoleVariableDefinition MakeFloatDefinition(const FString& Name, float DefaultValue)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = Name;
		Definition.Type = EDataConsoleVariableType::Float;
		Definition.DefaultValueFloat = DefaultValue;
		return Definition;
	}

	inline FDataConsoleVariableDefinition MakeStringDefinition(const FString& Name, const FString& DefaultValue)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = Name;
		Definition.Type = EDataConsoleVariableType::String;
		Definition.DefaultValueString = DefaultValue;
		return Definition;
	}

	// Creates a transient asset holding the provided definitions.
	inline TStrongObjectPtr<UDataConsoleVariableAsset> MakeAsset(TArray<FDataConsoleVariableDefinition> Definitions)
	{
		UDataConsoleVariableAsset* Asset = NewObject<UDataConsoleVariableAsset>(GetTransientPackage());
		Asset->ConsoleVariables = MoveTemp(Definitions);
		return TStrongObjectPtr<UDataConsoleVariableAsset>(Asset);
	}

	inline IConsoleVariable* FindVariable(const FString& Name)
	{
		return IConsoleManager::Get().FindConsoleVariable(*Name, /*bTrackFrequentCalls=*/false);
	}

	inline bool IsRegistered(const FString& Name)
	{
		return IConsoleManager::Get().FindConsoleObject(*Name, /*bTrackFrequentCalls=*/false) != nullptr;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
