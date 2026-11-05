// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantExternalAgentResolution.h"

#include "Containers/Array.h"

#include "AIAssistantExternalAgentMode.h"

namespace UE::AIAssistant
{
	FConfig ResolveExternalAgent(FConfig Config, const TOptional<FExternalAgentLaunch>& SettingsAgent)
	{
		if (!Config.Agent.IsSet() && SettingsAgent.IsSet())
		{
			FAgentConfig Agent;
			Agent.Command = SettingsAgent->Command;
			Agent.Arguments = SettingsAgent->Arguments;
			Config.Agent = MoveTemp(Agent);
		}
		// The agent alone decides the mode, so the URL tells pages that boot from it the same.
		// A main_url that already asks for the right mode stays as written, so the order of its
		// query is kept.
		const bool bEnabled = IsAgentProcessHostEnabled(Config);
		if (IsExternalAgentModeRequested(Config.MainUrl) != bEnabled)
		{
			Config.MainUrl = SetExternalAgentModeUrlParameter(Config.MainUrl, bEnabled);
		}
		return Config;
	}

	FString SetExternalAgentModeUrlParameter(const FString& Url, bool bEnabled)
	{
		FString BeforeFragment = Url;
		FString Fragment;
		int32 FragmentIndex = INDEX_NONE;
		if (Url.FindChar(TEXT('#'), FragmentIndex))
		{
			BeforeFragment = Url.Left(FragmentIndex);
			Fragment = Url.RightChop(FragmentIndex);
		}
		FString Path = BeforeFragment;
		FString Query;
		(void)BeforeFragment.Split(TEXT("?"), &Path, &Query);

		TArray<FString> Parts;
		Query.ParseIntoArray(Parts, TEXT("&"));
		// Match each name as the page decodes it, so an encoded spelling is removed too.
		const int32 Removed = Parts.RemoveAll([](const FString& Part) -> bool
		{
			FString Name = Part;
			(void)Part.Split(TEXT("="), &Name, nullptr);
			return IsExternalAgentModeRequested(TEXT("?") + Name + TEXT("=1"));
		});
		if (Removed == 0 && !bEnabled)
		{
			return Url;
		}
		if (bEnabled)
		{
			Parts.Add(ExternalAgentModeUrlParameter + TEXT("=1"));
		}
		return Parts.IsEmpty()
			? Path + Fragment
			: Path + TEXT("?") + FString::Join(Parts, TEXT("&")) + Fragment;
	}
}
