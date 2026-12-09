// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class TedsVersePathRegistry : ModuleRules
{
	public TedsVersePathRegistry(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "TEDSVPathReg";

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
		{
			// UEntityPrefab::FactoryTransactionAnnotation calls into this module from closed code.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PrivateDependencyModuleNames.AddRange(
				new[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"TypedElementFramework",
					"AssetRegistry",
					"TedsAssetData",
					"TedsVerseEntityFields",
					"TedsTypeInfo",
					"TedsQueryStack",
					"Projects",
					"VerseAssets",
					"VerseNative",
				});
		}
	}
}