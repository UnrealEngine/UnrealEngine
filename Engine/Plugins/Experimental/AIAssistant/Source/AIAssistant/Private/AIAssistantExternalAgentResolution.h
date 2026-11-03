// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

#include "AIAssistantConfig.h"
#include "AIAssistantCurrentConfig.h"

namespace UE::AIAssistant
{
	// Preserves Config, including its URL, when it names an agent. Otherwise, SettingsAgent
	// supplies the command and determines whether the URL enables external-agent mode.
	FConfig ResolveExternalAgent(FConfig Config, const TOptional<FExternalAgentLaunch>& SettingsAgent);

	// Removes every external-agent mode parameter from the query, then appends one set to "1"
	// when enabled. The fragment stays at the end.
	FString SetExternalAgentModeUrlParameter(const FString& Url, bool bEnabled);
}
