// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class TedsTableViewer : ModuleRules
{
	public TedsTableViewer(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		// Table viewer column and hierarchy observers can fire inside AutoRTFM transactions when actor rows are added or removed.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] {});
			PrivateIncludePaths.AddRange(new string[] {});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"MassCore",
					"TedsQueryStack",
					"TypedElementFramework",
					"TedsOperations",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"EditorWidgets",
					"Engine",
					"InputCore",
					"Slate",
					"SlateCore",
					"ToolMenus",
					"ToolWidgets",
					"WorkspaceMenuStructure",
				});
		}
	}
}
