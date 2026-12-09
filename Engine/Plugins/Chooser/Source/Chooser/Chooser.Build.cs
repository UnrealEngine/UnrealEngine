// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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