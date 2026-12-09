// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AgentPluginToolset/AgentPluginToolsetSettings.h"

#include "AgentPluginToolset.h"
#include "UObject/UnrealType.h"

TArray<FString> UAgentPluginToolsetSettings::GetAgentPluginDirectoryPaths() const
{
	TArray<FString> Paths;
	Paths.Reserve(AgentPluginDirectories.Num());
	for (const FDirectoryPath& Directory : AgentPluginDirectories)
	{
		Paths.Add(Directory.Path);
	}
	return UAgentPluginToolset::NormalizeAgentPluginDirectories(Paths);
}

void UAgentPluginToolsetSettings::SetAgentPluginDirectoryPaths(const TArray<FString>& AgentPluginDirectoryPaths)
{
	const TArray<FString> NormalizedPaths = UAgentPluginToolset::NormalizeAgentPluginDirectories(AgentPluginDirectoryPaths);
	AgentPluginDirectories.Reset(NormalizedPaths.Num());
	for (const FString& Path : NormalizedPaths)
	{
		AgentPluginDirectories.Add(FDirectoryPath{ Path });
	}
	SaveConfig();
	ApplySettings();
}

void UAgentPluginToolsetSettings::ApplySettings() const
{
	UAgentPluginToolset::SetApplicationAgentPluginDirectories(GetAgentPluginDirectoryPaths());
}

#if WITH_EDITOR
void UAgentPluginToolsetSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	const FName MemberName = PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty->GetFName() : PropertyChangedEvent.GetPropertyName();
	if (MemberName == GET_MEMBER_NAME_CHECKED(UAgentPluginToolsetSettings, AgentPluginDirectories) && PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		ApplySettings();
	}
}

// An undo or a redo restores only the property, so this override saves and applies the restored directories.
// A transaction on the default object also records the other objects of the class. SaveConfig on one of them
// copies its directories into the default object, so only the default object saves and applies.
void UAgentPluginToolsetSettings::PostEditUndo()
{
	Super::PostEditUndo();
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		SaveConfig();
		ApplySettings();
	}
}
#endif
