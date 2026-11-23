// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealObjectPtrTool : ModuleRules
{
	public UnrealObjectPtrTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("MainLoop");
		PrivateDependencyModuleNames.Add("Projects");
	}
}
