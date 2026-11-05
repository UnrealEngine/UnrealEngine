// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsOutliner : ModuleRules
{
	public TedsOutliner(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		bForceIncludeTestsFolder = true;

		// Object rename notifications can originate in the transactionally-safe
		// package loader. Their delegate dispatch must be callable from closed code.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] {});
			PrivateIncludePaths.AddRange(new string[] {});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"EditorConfig",
					"EditorFramework",
					"EditorWidgets",
					"Engine",
					"MassCore",
					"SceneOutliner",
					"Slate",
					"SlateCore",
					"TedsTableViewer",
					"TypedElementFramework",
					"TypedElementRuntime"
				});
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"WorkspaceMenuStructure",
					"EditorStyle",
					"UnrealEd", // FEditorUndoClient used by SSceneOutliner
					"ToolMenus",
					"ApplicationCore",
					"TedsAlerts",
					"TedsTableViewer",
					"ToolWidgets",
					"InputCore",
					"LevelEditor",
					"TedsQueryStack",
					"SourceControl",
					"TedsActorCompatibility",
					"TedsAssetData",
					"TedsOperations",
					"LevelInstanceEditor",
					"TedsEditorCompatibility",
					"TedsEverythingPicker"
				});

			DynamicallyLoadedModuleNames.AddRange(new string[] {});
		}
	}
}
