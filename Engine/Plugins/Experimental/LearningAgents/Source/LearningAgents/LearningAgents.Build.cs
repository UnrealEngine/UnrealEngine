// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LearningAgents : ModuleRules
{
	public LearningAgents(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Learning",
				"NNERuntimeBasicCpu",
			});
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"NNE",
				"Json",
				"JsonUtilities",
			});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "DesktopPlatform", "Slate" });
		}
	}
}
