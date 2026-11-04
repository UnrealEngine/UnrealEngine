// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GameplayBotsToolset : ModuleRules
{
	public GameplayBotsToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"GameplayBots",
				"GameplayBotsCombat",
				"GameplayBotsMovement",
				"ToolsetRegistry",
			}
		);
	}
}
