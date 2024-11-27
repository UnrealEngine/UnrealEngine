// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MusicalMode : ModuleRules
{
	public MusicalMode(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"MovieScene",
				"TimeManagement",
				"MusicEnvironment",
			}
		);
	}
}
