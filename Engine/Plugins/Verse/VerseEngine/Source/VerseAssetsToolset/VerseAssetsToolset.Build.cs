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
				"PropertyEditor",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UnrealEd",
				"VerseAssets",
				"VerseAssetsEditor",
				"VerseNative",
			}
		);
	}
}
