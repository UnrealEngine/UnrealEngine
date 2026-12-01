// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GameplayDebuggerTests : ModuleRules
	{
		public GameplayDebuggerTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AITestSuite",
					"AsyncFunctionResult",
					"Core",
					"CoreUObject",
					"CQTest",
					"Engine",
					"GameplayDebugger",
					"GameplayDebuggerEditor",
					"LevelEditor",
					"NavigationSystem",
					"UnrealEd",
				}
			);

			SetupGameplayDebuggerSupport(Target);
			// PIENetworkComponent's inline code calls into Iris
			SetupIrisSupport(Target);
		}
	}
}
