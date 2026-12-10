// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Experimental test module. please refrain from depending on it until this warning is removed
public class TedsFeatureOrchestrator : ModuleRules
{
	public TedsFeatureOrchestrator(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		ShortName = "TedsFeatOrch";

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] { });
			PrivateIncludePaths.AddRange(new string[] { });

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Signals",
					"Slate",
					"SlateCore",
					"ToolMenus",
					"TypedElementFramework",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
					// The space picker's segments are right-clicked for their menu.
					"InputCore",
					// A space's layout is copied through its JSON form to change its tab states.
					"Json",
					"SourceControl",
					"UnrealEd",
				});
		}
	}
}
