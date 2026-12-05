// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsContentBrowser : ModuleRules
{
	public TedsContentBrowser(ReadOnlyTargetRules Target) : base(Target)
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
					"CoreUObject",
					"SlateCore",
					"TypedElementFramework"
				});
			
			PrivateDependencyModuleNames.AddRange(
            	new string[]
            	{
		            "AssetRegistry",
		            "Engine",
		            "Slate",
		            "TedsTableViewer",
		            "ContentBrowser",
		            "ContentBrowserData",
		            "EditorFramework",
		            "EditorViewport",
		            "InputCore",
					"TedsAlerts",
		            "TedsAssetData",
		            "ToolWidgets",
		            "TedsQueryStack",
		            "TypedElementRuntime",
		            "UnrealEd"
            	});
			
			DynamicallyLoadedModuleNames.AddRange(new string[] {});
		}
	}
}
