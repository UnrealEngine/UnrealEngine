// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
