// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UninstallHelper : ModuleRules
{
	public UninstallHelper(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new []
		{
			"BuildSettings",
			"Core",
			"Projects"
		});
	}
}
