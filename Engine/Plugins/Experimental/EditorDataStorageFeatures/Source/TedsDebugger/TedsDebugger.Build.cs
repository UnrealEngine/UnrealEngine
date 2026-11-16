// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsDebugger : ModuleRules
{
	public TedsDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] {});
			PrivateIncludePaths.AddRange(new string[] {});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject"
				});
			
			PrivateDependencyModuleNames.AddRange(
            	new string[]
            	{
		            "ApplicationCore",
		            "EditorWidgets",
		            "Engine",
		            "InputCore",
		            "MassCore",
		            "SceneOutliner",
		            "Slate",
		            "SlateCore",
		            "StatusBar",
		            "TedsAlerts",
		            "TedsCompositeWidgets",
		            "TedsOutliner",
		            "TedsQueryStack",
		            "TedsTableViewer",
		            "ToolMenus",
		            "ToolWidgets",
		            "TypedElementFramework",
		            "UnrealEd",
		            "WorkspaceMenuStructure"
            	});
			
			DynamicallyLoadedModuleNames.AddRange(new string[] {});
		}
	}
}
