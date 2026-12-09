// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
