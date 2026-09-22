// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestGFP : ModuleRules
{
	public ModularTestGFP(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		bool bEnableModularTestRunner = (Target.Configuration != UnrealTargetConfiguration.Shipping) || Target.bBuildEditor;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameFeatures",
			"ModularTestFramework",
		});

		if (bEnableModularTestRunner)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"ModularTestRunner",
				"Projects",
			});
		}
	}
}
