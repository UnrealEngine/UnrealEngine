// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GameAIToolsTests : ModuleRules
	{
		public GameAIToolsTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AIGraph",
					"AIModule",
					"ApplicationCore",
					"AssetTools",
					"BehaviorTreeEditor",
					"BlueprintGraph",
					"Core",
					"CoreUObject",
					"Engine",
					"EnvironmentQueryEditor",
					"GameplayTags",
					"GraphEditor",
					"Slate",
					"SlateCore",
					"UnrealEd",
				}
			);

			// the EQS copy-paste test drives FEnvironmentQueryEditor, which its module keeps private
			PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("EnvironmentQueryEditor"), "Private"));
			// the blackboard scripting test listens to the module-private OnBlackboardKeyChanged that refreshes open Blackboard views
			PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("BehaviorTreeEditor"), "Private"));
		}
	}
}
