// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MultiUser/ConsoleVariableRemotePolicy.h"

#include "ConsoleVariablesEditorProjectSettings.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "UObject/UObjectGlobals.h"

namespace UE::ConsoleVariables::MultiUser::Private
{

namespace PolicyUtils
{
	static bool MatchesPattern(FStringView InName, FStringView InPattern)
	{
		InPattern = InPattern.TrimStartAndEnd();
		if (InPattern.IsEmpty())
		{
			return false;
		}

		if (InPattern.EndsWith(TEXT('*')))
		{
			const FStringView Prefix = InPattern.LeftChop(1);
			return !Prefix.IsEmpty() && InName.StartsWith(Prefix, ESearchCase::IgnoreCase);
		}

		return InName.Equals(InPattern, ESearchCase::IgnoreCase);
	}

	static bool IsValidConsoleVariableName(FStringView InName)
	{
		if (InName.IsEmpty())
		{
			return false;
		}

		for (const TCHAR Character : InName)
		{
			if (FChar::IsWhitespace(Character) || FChar::IsControl(Character))
			{
				return false;
			}
		}

		return true;
	}
}

const TCHAR* LexToString(ERemoteConsoleVariableVerdict InVerdict)
{
	switch (InVerdict)
	{
	case ERemoteConsoleVariableVerdict::Allowed:				return TEXT("allowed");
	case ERemoteConsoleVariableVerdict::InvalidName:			return TEXT("not a valid console variable name");
	case ERemoteConsoleVariableVerdict::NotAConsoleVariable:	return TEXT("not a registered console variable (remote console commands are never executed)");
	case ERemoteConsoleVariableVerdict::ReadOnly:				return TEXT("console variable is read-only");
	case ERemoteConsoleVariableVerdict::Cheat:					return TEXT("console variable is cheat-flagged");
	case ERemoteConsoleVariableVerdict::Denied:					return TEXT("console variable is on the Multi-User remote deny list");
	default:													return TEXT("unknown");
	}
}

TConstArrayView<const TCHAR*> GetBuiltInRemoteDeniedConsoleVariables()
{
	static const TCHAR* const DeniedConsoleVariables[] =
	{
		// Value is passed verbatim to GEngine->Exec when a high resolution screenshot is taken.
		TEXT("r.HighResScreenshot.AdditionalCmds"),
		// Opens a named pipe that executes console commands sent by an external process.
		TEXT("console.CmdLink.*"),
		// Python enablement, life-cycle and restrictive mode switches.
		TEXT("Engine.Python.*"),
		// Gates for extracting Python files / unsafe paths when importing .upack files.
		TEXT("PackFactory.*"),
		// Gate for executing non-local diff tools.
		TEXT("Editor.DiffAssetsCommandlet.AllowRemoteExecution"),
		// Remote Control web / websocket servers and Remote Control behavior (network exposed property and function access).
		TEXT("WebControl.*"),
		TEXT("RemoteControl.*"),
		// Multi-User's own behavior (e.g. Concert.IgnoreTransactionFilters disables the transaction filters).
		TEXT("Concert.*"),
		// Pixel Streaming signalling server address (redirects the local viewport stream to another server).
		TEXT("PixelStreaming2.ConnectionURL"),
		TEXT("PixelStreaming2.SignallingURL"),
		// HTTP test hooks that replace the responses of matching requests.
		TEXT("http.UrlPatternsTo*"),
	};
	return DeniedConsoleVariables;
}

FString SanitizeRemoteNameForLog(FStringView InName)
{
	constexpr int32 MaxLoggedLength = 128;

	FString Result;
	Result.Reserve(FMath::Min(InName.Len(), MaxLoggedLength) + 3);
	for (const TCHAR Character : InName.Left(MaxLoggedLength))
	{
		Result.AppendChar(FChar::IsControl(Character) ? TEXT('?') : Character);
	}

	if (InName.Len() > MaxLoggedLength)
	{
		Result.Append(TEXT("..."));
	}
	return Result;
}

FRemoteConsoleVariablePolicy FRemoteConsoleVariablePolicy::FromProjectSettings()
{
	FRemoteConsoleVariablePolicy Policy;
	if (const UConsoleVariablesEditorProjectSettings* Settings = GetDefault<UConsoleVariablesEditorProjectSettings>())
	{
		Policy.AdditionalDeniedPatterns = Settings->MultiUserRemoteDeniedConsoleVariables.Array();
		Policy.bAllowCheatConsoleVariables = Settings->bAllowMultiUserRemoteCheatConsoleVariables;
	}
	return Policy;
}

ERemoteConsoleVariableVerdict FRemoteConsoleVariablePolicy::Evaluate(FStringView InName) const
{
	if (!PolicyUtils::IsValidConsoleVariableName(InName))
	{
		return ERemoteConsoleVariableVerdict::InvalidName;
	}

	const FString NameString(InName);
	return Evaluate(InName, IConsoleManager::Get().FindConsoleObject(*NameString));
}

ERemoteConsoleVariableVerdict FRemoteConsoleVariablePolicy::Evaluate(FStringView InName, IConsoleObject* InConsoleObject) const
{
	if (!PolicyUtils::IsValidConsoleVariableName(InName))
	{
		return ERemoteConsoleVariableVerdict::InvalidName;
	}

	// Only registered console variables can be applied remotely. Console commands and names that are only handled by
	// Exec handlers (e.g. "py") are refused.
	if (!InConsoleObject || !InConsoleObject->AsVariable())
	{
		return ERemoteConsoleVariableVerdict::NotAConsoleVariable;
	}

	if (InConsoleObject->TestFlags(ECVF_ReadOnly))
	{
		return ERemoteConsoleVariableVerdict::ReadOnly;
	}

	if (!bAllowCheatConsoleVariables && InConsoleObject->TestFlags(ECVF_Cheat))
	{
		return ERemoteConsoleVariableVerdict::Cheat;
	}

	if (IsDenied(InName))
	{
		return ERemoteConsoleVariableVerdict::Denied;
	}

	return ERemoteConsoleVariableVerdict::Allowed;
}

IConsoleVariable* FRemoteConsoleVariablePolicy::ResolveAllowedVariable(FStringView InName, ERemoteConsoleVariableVerdict& OutVerdict) const
{
	if (!PolicyUtils::IsValidConsoleVariableName(InName))
	{
		OutVerdict = ERemoteConsoleVariableVerdict::InvalidName;
		return nullptr;
	}

	const FString NameString(InName);
	IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(*NameString);
	OutVerdict = Evaluate(InName, ConsoleObject);
	if (OutVerdict != ERemoteConsoleVariableVerdict::Allowed || !ConsoleObject)
	{
		return nullptr;
	}
	return ConsoleObject->AsVariable();
}

bool FRemoteConsoleVariablePolicy::IsDenied(FStringView InName) const
{
	for (const TCHAR* Pattern : GetBuiltInRemoteDeniedConsoleVariables())
	{
		if (PolicyUtils::MatchesPattern(InName, Pattern))
		{
			return true;
		}
	}

	for (const FString& Pattern : AdditionalDeniedPatterns)
	{
		if (PolicyUtils::MatchesPattern(InName, Pattern))
		{
			return true;
		}
	}

	return false;
}

}
