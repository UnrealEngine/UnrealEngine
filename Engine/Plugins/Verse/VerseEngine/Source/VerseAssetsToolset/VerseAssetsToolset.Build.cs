// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
