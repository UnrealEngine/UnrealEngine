// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GameplayTags : ModuleRules
	{
		public GameplayTags(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange([
				"Core",
				"CoreUObject",
				"Engine",
				"DeveloperSettings"
			]);

			PrivateDependencyModuleNames.AddRange([
				"AutoRTFM",
				"Projects",
				"NetCore",
				"Json",
				"JsonUtilities"
			]);

			if (Target.bCompileAgainstEditor)
			{
				PrivateDependencyModuleNames.AddRange([
					"SlateCore",
					"Slate"
				]);
			}

			SetupIrisSupport(Target);
		}
	}
}
