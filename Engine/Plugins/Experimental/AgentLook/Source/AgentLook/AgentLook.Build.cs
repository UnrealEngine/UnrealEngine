// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 lane harness (REN-22): the look camera driver. See Private/AgentLookModule.cpp.

using UnrealBuildTool;

public class AgentLook : ModuleRules
{
	public AgentLook(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json" });
	}
}
