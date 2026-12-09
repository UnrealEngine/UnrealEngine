// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseTedsContentBrowser : ModuleRules
{
	public VerseTedsContentBrowser(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",
			"AssetDefinition",
			"AssetRegistry",
			"AssetTools",
			"ContentBrowser",
			"ContentBrowserAssetDataSource",
			"ContentBrowserData",
			"Engine",
			"Entity",
			"Projects",
			"Slate",
			"SlateCore",
			"Solaris",
			"TedsAssetData",
			"TedsContentBrowser",
			"TedsTableViewer",
			"TedsTypeInfo",
			"TedsVerseEntityFields",
			"TedsVersePathRegistry",
			"ToolMenus",
			"TypedElementFramework",
			"UnrealEd",
		});
	}
}
