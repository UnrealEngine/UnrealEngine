// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

#include "AIAssistantConfig.h"
#include "AIAssistantCurrentConfig.h"

namespace UE::AIAssistant
{
	// Preserves the agent Config names, and otherwise takes the command from SettingsAgent. Sets
	// the URL's external-agent mode parameter to whether an agent runs, for pages that boot from it.
	FConfig ResolveExternalAgent(FConfig Config, const TOptional<FExternalAgentLaunch>& SettingsAgent);

	// Removes every external-agent mode parameter from the query, then appends one set to "1"
	// when enabled. The fragment stays at the end.
	FString SetExternalAgentModeUrlParameter(const FString& Url, bool bEnabled);
}
