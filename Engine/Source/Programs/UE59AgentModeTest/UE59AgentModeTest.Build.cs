// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UE59AgentModeTest : ModuleRules
{
	public UE59AgentModeTest(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("Projects");
	}
}
