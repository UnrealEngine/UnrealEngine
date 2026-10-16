// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseAssetsToolset : ModuleRules
{
	public VerseAssetsToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"Engine",
				"Json",
				"PropertyEditor",      // PropertyAccessCheck.h: the project's asset reference policy.
				"ToolsetRegistry",
				"ToolsetRegistryEditor", // UToolsetLibrary, the path the specs write through.
				"UnrealEd",
				"VerseAssets",
				"VerseAssetsEditor",
			}
		);
	}
}
