// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestRunner : ModuleRules
{
	public ModularTestRunner(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		bool bEnableModularTestRunner = Target.bBuildEditor || Target.Configuration != UnrealTargetConfiguration.Shipping;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModularTestFramework",
		});

		PrivateDependencyModuleNames.Add("ModularTestCore");
		PrivateDependencyModuleNames.Add("RenderCore");

		if (bEnableModularTestRunner)
		{
			PublicDependencyModuleNames.Add("ModularTestResolver");

			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"GameFeatures",
				"Json",
				"JsonUtilities",
				"Projects",
				"AssetRegistry",
				"ControlFlows",
				"AutomationController",
				"AutomationWorker",
			});

			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.Add("MessageLog");
				PrivateDependencyModuleNames.Add("UnrealEd");

				// Soft dependency - include path only, no link. Python support is editor-only.
				PrivateIncludePathModuleNames.Add("PythonScriptPlugin");
			}
		}
	}
}
