// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommandLine/SubmitToolProviderSelector.h"

#include "CommandLine/CmdLineParameters.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "SubmitToolCoreUtils.h"

namespace SubmitToolProviderSelectorPrivate
{
	bool bLoreSupportedInBuild = true;

	FSubmitToolProviderSelection SelectIgnoringBuildSupport(const FSubmitToolProviderInputs& InInputs);
}

FSubmitToolProviderSelection FSubmitToolProviderSelector::Select(const FSubmitToolProviderInputs& InInputs)
{
	FSubmitToolProviderSelection Selection = SubmitToolProviderSelectorPrivate::SelectIgnoringBuildSupport(InInputs);
	if (Selection.IsLore() && !InInputs.bLoreSupported)
	{
		// Lore selected on a binary that cannot run it would fail on every Lore call instead of once here.
		Selection.Provider = ESubmitToolProvider::Perforce;
		Selection.SessionError = FString::Printf(TEXT("This build has no Lore support, so the Lore workspace '%s' cannot be used (reason: %s). Use a build with Lore support, or pass -%s perforce for a Perforce workspace."),
			*InInputs.RootDir, GetReasonName(Selection.Reason), *FSubmitToolCmdLine::Provider);
	}
	return Selection;
}

FSubmitToolProviderSelection SubmitToolProviderSelectorPrivate::SelectIgnoringBuildSupport(const FSubmitToolProviderInputs& InInputs)
{
	FSubmitToolProviderSelection Selection;
	const FString Value = InInputs.ProviderValue.TrimStartAndEnd().TrimQuotes().TrimStartAndEnd();
	const bool bProviderPerforce = Value.Equals(TEXT("perforce"), ESearchCase::IgnoreCase);
	const bool bProviderLore = Value.Equals(TEXT("lore"), ESearchCase::IgnoreCase);
	if (InInputs.bHasProvider && !bProviderPerforce && !bProviderLore)
	{
		Selection.ParameterError = Value.IsEmpty()
			? FString::Printf(TEXT("Command Line argument '-%s' has no value; expected 'perforce' or 'lore'."), *FSubmitToolCmdLine::Provider)
			: FString::Printf(TEXT("Command Line argument '-%s' value '%s' is invalid; expected 'perforce' or 'lore'."), *FSubmitToolCmdLine::Provider, *Value);
	}

	if (InInputs.bLoreDisabled)
	{
		Selection.Provider = ESubmitToolProvider::Perforce;
		Selection.Reason = ESubmitToolProviderReason::Disabled;
		return Selection;
	}

	if (InInputs.bHasProvider && bProviderPerforce)
	{
		Selection.Provider = ESubmitToolProvider::Perforce;
		Selection.Reason = ESubmitToolProviderReason::Explicit;
		return Selection;
	}
	if (InInputs.bHasProvider && bProviderLore)
	{
		Selection.Provider = ESubmitToolProvider::Lore;
		Selection.Reason = ESubmitToolProviderReason::Explicit;
		if (!InInputs.bRootHasLoreMarker)
		{
			Selection.SessionError = FString::Printf(TEXT("-%s lore was given, but -%s '%s' is not a Lore workspace (no .lore/config.toml or .urc/config.toml in it)."),
				*FSubmitToolCmdLine::Provider, *FSubmitToolCmdLine::RootDir, *InInputs.RootDir);
		}
		return Selection;
	}

	if (InInputs.bHasChangelist || InInputs.bHasPerforceConnectionArgs)
	{
		Selection.Provider = ESubmitToolProvider::Perforce;
		Selection.Reason = ESubmitToolProviderReason::P4Args;
	}
	else if (InInputs.bRootHasP4Config)
	{
		Selection.Provider = ESubmitToolProvider::Perforce;
		Selection.Reason = ESubmitToolProviderReason::P4Config;
	}
	else if (InInputs.bRootHasLoreMarker)
	{
		Selection.Provider = ESubmitToolProvider::Lore;
		Selection.Reason = ESubmitToolProviderReason::LoreMarker;
	}
	else
	{
		Selection.Provider = ESubmitToolProvider::Perforce;
		Selection.Reason = ESubmitToolProviderReason::Default;
	}
	return Selection;
}

FSubmitToolProviderSelection FSubmitToolProviderSelector::Select(const FCmdLineParameters& InCmdLine, const FString& InRootDir)
{
	FSubmitToolProviderInputs Inputs;
	Inputs.bHasProvider = InCmdLine.Contains(FSubmitToolCmdLine::Provider);
	InCmdLine.GetValue(FSubmitToolCmdLine::Provider, Inputs.ProviderValue);
	Inputs.bHasChangelist = InCmdLine.Contains(FSubmitToolCmdLine::P4ChangeList);
	Inputs.bHasPerforceConnectionArgs = InCmdLine.Contains(FSubmitToolCmdLine::P4Server)
		|| InCmdLine.Contains(FSubmitToolCmdLine::P4Client)
		|| InCmdLine.Contains(FSubmitToolCmdLine::P4User);
	Inputs.bRootHasLoreMarker = FSubmitToolCoreUtils::IsLoreWorkspace(InRootDir);
	Inputs.RootDir = InRootDir;

	const FString Disable = FPlatformMisc::GetEnvironmentVariable(DisableLoreEnvVar).TrimStartAndEnd();
	Inputs.bLoreDisabled = Disable == TEXT("1") || Disable.Equals(TEXT("true"), ESearchCase::IgnoreCase);
	Inputs.bLoreSupported = IsLoreSupportedInBuild();

	// P4CONFIG names the file; unset, the names FCmdLineParameters::ConfigurePerforce also reads.
	TArray<FString> P4ConfigNames;
	if (const FString Named = FPlatformMisc::GetEnvironmentVariable(TEXT("P4CONFIG")).TrimStartAndEnd(); !Named.IsEmpty())
	{
		P4ConfigNames.Add(FPaths::GetCleanFilename(Named));
	}
	else
	{
		P4ConfigNames = { TEXT("p4config.txt"), TEXT(".p4config.txt"), TEXT(".p4config") };
	}
	Inputs.bRootHasP4Config = !InRootDir.IsEmpty() && P4ConfigNames.ContainsByPredicate([&InRootDir](const FString& InName)
	{
		return FPaths::FileExists(FPaths::Combine(InRootDir, InName));
	});
	return Select(Inputs);
}

const TCHAR* FSubmitToolProviderSelector::GetProviderName(ESubmitToolProvider InProvider)
{
	return InProvider == ESubmitToolProvider::Lore ? TEXT("lore") : TEXT("perforce");
}

const TCHAR* FSubmitToolProviderSelector::GetReasonName(ESubmitToolProviderReason InReason)
{
	switch (InReason)
	{
	case ESubmitToolProviderReason::Explicit:
		return TEXT("explicit");
	case ESubmitToolProviderReason::P4Args:
		return TEXT("p4-args");
	case ESubmitToolProviderReason::LoreMarker:
		return TEXT("lore-marker");
	case ESubmitToolProviderReason::Disabled:
		return TEXT("disabled");
	case ESubmitToolProviderReason::P4Config:
		return TEXT("p4-config");
	default:
		return TEXT("default");
	}
}

FString FSubmitToolProviderSelector::Describe(const FSubmitToolProviderSelection& InSelection)
{
	return InSelection.IsLore() ? TEXT("Lore") : TEXT("Perforce");
}

void FSubmitToolProviderSelector::SetLoreSupportedInBuild(bool bInSupported)
{
	SubmitToolProviderSelectorPrivate::bLoreSupportedInBuild = bInSupported;
}

bool FSubmitToolProviderSelector::IsLoreSupportedInBuild()
{
	return SubmitToolProviderSelectorPrivate::bLoreSupportedInBuild;
}
