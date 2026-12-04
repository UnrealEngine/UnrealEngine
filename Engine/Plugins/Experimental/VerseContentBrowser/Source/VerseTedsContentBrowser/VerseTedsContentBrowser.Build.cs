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
			"AssetRegistry",
			"AssetTools",
			"ContentBrowser",
			"ContentBrowserData",
			"Engine",
			"Projects",
			"Slate",
			"SlateCore",
			"TedsAssetData",
			"TedsContentBrowser",
			"TedsTableViewer",
			"TedsVerseEntityFields",
			"TedsVersePathRegistry",
			"TypedElementFramework",
			"UnrealEd",
		});
	}
}
