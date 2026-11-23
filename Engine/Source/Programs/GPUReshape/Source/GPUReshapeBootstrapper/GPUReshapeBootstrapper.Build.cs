// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GPUReshapeBootstrapper : ModuleRules
{
	public GPUReshapeBootstrapper(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("MainLoop");
		PrivateDependencyModuleNames.Add("Projects");
	}
}