// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UninstallHelper : ModuleRules
{
	public UninstallHelper(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		PublicIncludePaths.Add("Runtime/Launch/Public");
		PrivateIncludePaths.Add("Runtime/Launch/Private");
		
		PrivateDependencyModuleNames.AddRange(new []
		{
			"BuildSettings",
			"Core",
			"Projects"
		});
	}
}
