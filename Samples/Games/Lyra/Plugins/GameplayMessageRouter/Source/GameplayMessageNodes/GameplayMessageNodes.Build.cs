// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GameplayMessageNodes : ModuleRules
{
	public GameplayMessageNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"Engine",
			"PropertyEditor",
			"GameplayMessageRuntime",
			"UnrealEd"
		]);

		PublicDependencyModuleNames.AddRange([
			"BlueprintGraph",
		]);

		PrivateIncludePaths.AddRange([
		]);

		PublicIncludePaths.AddRange([
		]);
	}
}
