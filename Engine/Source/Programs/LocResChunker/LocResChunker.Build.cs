// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LocResChunker : ModuleRules
{
	public LocResChunker(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		bTreatAsEngineModule = true;

		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(new string[] {
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"DeveloperToolSettings",
			"IoStoreUtilities",
			"Localization",
			"Projects",
		});
	}
}
