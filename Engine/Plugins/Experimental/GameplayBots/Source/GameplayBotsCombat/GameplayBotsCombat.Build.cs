// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GameplayBotsCombat : ModuleRules
	{
		public GameplayBotsCombat(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"GameplayBots"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AIModule",
					"GameplayBotsMovement"
				}
			);
		}
	}
}
