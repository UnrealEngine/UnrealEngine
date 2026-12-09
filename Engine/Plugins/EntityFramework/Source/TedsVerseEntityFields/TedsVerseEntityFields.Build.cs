// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class TedsVerseEntityFields : ModuleRules
{
	public TedsVerseEntityFields(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "TEDSVerseEntityFields";

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
		{
			// Closed entity/component undo annotation paths call into this module.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"TypedElementFramework",
				});
		}
	}
}
