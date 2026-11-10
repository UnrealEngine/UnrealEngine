// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LearningCoreTests : ModuleRules
{
	public LearningCoreTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Json",
				"Learning",
				"LearningTraining",
				"ModularTestFramework",
			}
		);
	}
}
