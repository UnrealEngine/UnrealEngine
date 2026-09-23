// Copyright Epic Games, Inc. All Rights Reserved.

#include "Variables/VariablePickerArgs.h"

namespace UE::UAF::Editor
{

void FVariablePickerArgs::SetExcludedScopesFromMetadata(const FString& InExcludeScopeString, bool bInputVariableReference)
{
	ExcludedScopes.Reset();

	if (bInputVariableReference)
	{
		return;
	}

	TArray<FString> Tokens;
	InExcludeScopeString.ParseIntoArray(Tokens, TEXT(","));
	for (FString& Token : Tokens)
	{
		Token.TrimStartAndEndInline();
		if (Token == TEXT("Input"))
		{
			ExcludedScopes.AddUnique(EUAFVariableScope::Input);
		}
		else if (Token == TEXT("Internal"))
		{
			ExcludedScopes.AddUnique(EUAFVariableScope::Internal);
		}
		else if (Token == TEXT("Local"))
		{
			ExcludedScopes.AddUnique(EUAFVariableScope::Local);
		}
	}
}

bool FVariablePickerArgs::IsScopeAllowed(EAnimNextExportedVariableFlags InFlags) const
{
	const EUAFVariableScope Scope = EnumHasAnyFlags(InFlags, EAnimNextExportedVariableFlags::Input)
		? EUAFVariableScope::Input
		: (EnumHasAnyFlags(InFlags, EAnimNextExportedVariableFlags::Public) ? EUAFVariableScope::Internal : EUAFVariableScope::Local);
	return !ExcludedScopes.Contains(Scope);
}

bool FVariablePickerArgs::RequiresScopeFlags() const
{
	// The Input flag is only needed when Input and Internal are filtered differently.
	return ExcludedScopes.Contains(EUAFVariableScope::Input) != ExcludedScopes.Contains(EUAFVariableScope::Internal);
}

}
