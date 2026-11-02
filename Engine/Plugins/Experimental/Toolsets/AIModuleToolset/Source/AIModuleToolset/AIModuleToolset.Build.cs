// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AIModuleToolset : ModuleRules
{
	public AIModuleToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"AIModule",
				"ToolsetRegistry",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"AIGraph",
				"AssetTools",
				"BehaviorTreeEditor",
				"BlueprintGraph",
				"EnvironmentQueryEditor",
				"ToolsetRegistryEditor",
				"UnrealEd",
			}
		);
	}
}
