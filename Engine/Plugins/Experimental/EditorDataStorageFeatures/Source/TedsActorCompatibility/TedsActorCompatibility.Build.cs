// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class TedsActorCompatibility : ModuleRules
{
	public TedsActorCompatibility(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled; // This module subscribes to UWorld::OnActorDestroyed, which can be broadcast inside an AutoRTFM transaction.

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] { });
			PrivateIncludePaths.AddRange(new string[] { });

			PrivateIncludePathModuleNames.AddRange(new string[] { "LevelEditor" });

			PublicDependencyModuleNames.AddRange(new string[] { });
			PrivateDependencyModuleNames.AddRange(
				new string[] 
				{
					"Core",
					"CoreUObject",
					"EditorFramework",
					"Engine",
					"TypedElementFramework",
					"UnrealEd",
					"TedsQueryStack",
					"WorkspaceMenuStructure",
					"TedsTableViewer",
					"SlateCore",
					"Slate",
					"LevelInstanceEditor",
					"TedsEditorCompatibility"
				});

			DynamicallyLoadedModuleNames.AddRange(new string[] { });
		}
	}
}