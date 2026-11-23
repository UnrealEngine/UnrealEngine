// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LocResChunker : ModuleRules
{
	public LocResChunker(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"ApplicationCore",
			"Core",
			"MainLoop",
			"CoreUObject",
			"DeveloperToolSettings",
			"IoStoreUtilities",
			"Localization",
			"Projects",
		});
	}
}
