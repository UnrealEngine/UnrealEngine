// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataConsoleVariableRegistrar.h"

#include "DataConsoleVariableAsset.h"
#include "DataConsoleVariableDefinition.h"
#include "DataDrivenConsoleVariablesLog.h"
#include "HAL/IConsoleManager.h"
#include "UObject/SoftObjectPath.h"

FDataConsoleVariableRegistrar GDataConsoleVariableRegistrar;

void FDataConsoleVariableRegistrar::SyncAsset(const UDataConsoleVariableAsset& Asset)
{
	check(IsInGameThread());

	// Fully rebuild this asset's variables so renames, retypes and removals are all handled.
	UnregisterAsset(Asset);

	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	FOwnedVariables NewEntry;

	for (const FDataConsoleVariableDefinition& Definition : Asset.ConsoleVariables)
	{
		if (!Definition.IsValid())
		{
			UE_LOG(LogDataDrivenConsoleVariables, Warning, TEXT("Skipping console variable with an empty name in asset '%s'."), *Asset.GetPathName());
			continue;
		}

		const FString VariableName = Definition.GetSanitizedName();
		const FName VariableKey(*VariableName);

		if (OwnedNames.Contains(VariableKey))
		{
			UE_LOG(LogDataDrivenConsoleVariables, Warning, TEXT("Console variable '%s' from asset '%s' is already defined by another data asset; skipping."), *VariableName, *Asset.GetPathName());
			continue;
		}

		if (ConsoleManager.FindConsoleObject(*VariableName) != nullptr)
		{
			UE_LOG(LogDataDrivenConsoleVariables, Warning, TEXT("Console variable '%s' from asset '%s' already exists in the console manager; skipping."), *VariableName, *Asset.GetPathName());
			continue;
		}

		IConsoleVariable* Variable = nullptr;
		switch (Definition.Type)
		{
		case EDataConsoleVariableType::Bool:
			Variable = ConsoleManager.RegisterConsoleVariable(*VariableName, Definition.bDefaultValue, *Definition.HelpText, ECVF_Default);
			break;
		case EDataConsoleVariableType::Int:
			Variable = ConsoleManager.RegisterConsoleVariable(*VariableName, Definition.DefaultValueInt, *Definition.HelpText, ECVF_Default);
			break;
		case EDataConsoleVariableType::Float:
			Variable = ConsoleManager.RegisterConsoleVariable(*VariableName, Definition.DefaultValueFloat, *Definition.HelpText, ECVF_Default);
			break;
		case EDataConsoleVariableType::String:
			Variable = ConsoleManager.RegisterConsoleVariable(*VariableName, Definition.DefaultValueString, *Definition.HelpText, ECVF_Default);
			break;
		default:
			checkNoEntry();
			break;
		}

		if (Variable == nullptr)
		{
			UE_LOG(LogDataDrivenConsoleVariables, Warning, TEXT("Failed to register console variable '%s' from asset '%s'."), *VariableName, *Asset.GetPathName());
			continue;
		}

		NewEntry.Variables.Add(FOwnedVariable{ VariableKey, Variable });
		OwnedNames.Add(VariableKey);

		UE_LOG(LogDataDrivenConsoleVariables, Verbose, TEXT("Registered console variable '%s' from asset '%s'."), *VariableName, *Asset.GetPathName());
	}

	if (NewEntry.Variables.Num() > 0)
	{
		OwnedByAsset.Add(FSoftObjectPath(&Asset), MoveTemp(NewEntry));
	}
}

void FDataConsoleVariableRegistrar::UnregisterAsset(const UDataConsoleVariableAsset& Asset)
{
	UnregisterAssetByPath(FSoftObjectPath(&Asset));
}

void FDataConsoleVariableRegistrar::UnregisterAssetByPath(const FSoftObjectPath& AssetPath)
{
	check(IsInGameThread());

	if (FOwnedVariables* Entry = OwnedByAsset.Find(AssetPath))
	{
		UnregisterEntry(*Entry);
		OwnedByAsset.Remove(AssetPath);
	}
}

void FDataConsoleVariableRegistrar::UnregisterAll()
{
	check(IsInGameThread());

	for (TPair<FSoftObjectPath, FOwnedVariables>& Pair : OwnedByAsset)
	{
		UnregisterEntry(Pair.Value);
	}

	OwnedByAsset.Empty();
	OwnedNames.Empty();
}

void FDataConsoleVariableRegistrar::UnregisterEntry(FOwnedVariables& Entry)
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();

	for (const FOwnedVariable& Owned : Entry.Variables)
	{
		const FString VariableName = Owned.Name.ToString();

		if (ConsoleManager.FindConsoleObject(*VariableName, /*bTrackFrequentCalls=*/false) == Owned.Object)
		{
			ConsoleManager.UnregisterConsoleObject(*VariableName, /*bKeepState=*/false);
		}

		OwnedNames.Remove(Owned.Name);
	}

	Entry.Variables.Reset();
}
