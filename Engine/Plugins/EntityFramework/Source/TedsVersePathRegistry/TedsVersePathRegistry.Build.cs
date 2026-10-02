// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsVersePathRegistry : ModuleRules
{
	public TedsVersePathRegistry(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "TEDSVPathReg";

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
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