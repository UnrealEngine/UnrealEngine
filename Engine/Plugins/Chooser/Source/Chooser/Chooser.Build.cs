// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class Chooser : ModuleRules
	{
		public Chooser(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange([
				"GameplayTags",
			]);

			PrivateDependencyModuleNames.AddRange([
				"Core",
				"CoreUObject",
				"Engine",
				"AnimationCore",
				"AnimGraphRuntime",
				"BlendStack",
				"TraceLog",
				"RewindDebuggerRuntimeInterface",
				// ... add private dependencies that you statically link with here ...
			]);

			if (Target.bBuildEditor == true)
			{
				PublicIncludePathModuleNames.AddRange([
					"UnrealEd",
				]);

				PrivateDependencyModuleNames.AddRange([
					"BlueprintGraph",
				]);
			}
		}
	}
}