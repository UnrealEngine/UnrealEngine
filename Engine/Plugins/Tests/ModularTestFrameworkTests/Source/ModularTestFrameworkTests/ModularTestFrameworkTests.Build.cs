// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestFrameworkTests : ModuleRules
{
	public ModularTestFrameworkTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"Json",
			"ModularTestResolver",
			"ModularTestFramework",
			"ModularTestRunner",
			"AutomationMessages",
			"ControlFlows",
			"Projects",
			"Messaging",
			"MessagingCommon",
		});
	}
}
