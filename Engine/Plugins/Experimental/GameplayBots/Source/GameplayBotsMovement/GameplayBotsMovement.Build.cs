// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GameplayBotsMovement : ModuleRules
	{
		public GameplayBotsMovement(ReadOnlyTargetRules Target) : base(Target)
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
					"NavigationSystem"
				}
			);
		}
	}
}
