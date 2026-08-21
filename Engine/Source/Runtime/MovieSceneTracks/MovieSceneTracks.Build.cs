// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MovieSceneTracks : ModuleRules
{
	public MovieSceneTracks(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"MovieScene",
				"TimeManagement",
				"AnimationCore",
				"Constraints",
				"AudioMixer",
				"SlateCore" 
			});

		PrivateDependencyModuleNames.AddRange(new string[]
			{
				"AnimGraphRuntime",
				"AssetRegistry",
				"PropertyPath"
			});

		if (Target.bBuildWithEditorOnlyData && Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
				{
					"EditorFramework"
				});
			PrivateIncludePathModuleNames.AddRange([
				"UnrealEd",
			]);
		}

		SetupIrisSupport(Target);
	}
}
